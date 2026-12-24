#include <string.h>

#include "openai_codec.h"
#include "openai_stream.h"
#include "spisor/allocation.h"
#include "naula/json.h"
#include "spisor/json_write.h"
#include "wire_read.h"

static const char DONE_PAYLOAD[] = "[DONE]";
static const char DONE_BEFORE_MESSAGE[] = "the stream sent [DONE] before any message";
static const char OTHER_CHOICE[] = "more than one choice is not supported";

static const char *const ERROR_CONSUMED[] = {"type", "message"};

static const wire_refusal_reason TOO_MANY_BLOCKS = {
    "the stream has more than 4096 pieces of content in one answer, which no answer has",
    "ask again, or ask another server: this one's streams do not end"};

/** Puts an entry in the feed's table; 0, the feed refused or out of memory, when it cannot hold one more. */
static int remember(openai_decode_feed *feed, index_map *copy, const index_map *held, uint64_t key, uint64_t index) {
    if (copy->count >= INDEX_MAP_MOST_OF_A_STREAM) {
        feed->base.refused = &TOO_MANY_BLOCKS;
        return 0;
    }
    int is_put = index_map_put(copy, held, key, index);
    feed->base.reader.out_of_memory |= !is_put;
    return is_put;
}

static void add_indexed(openai_decode_feed *feed, uint32_t kind, uint64_t index) {
    forebay_ir_event *event = event_feed_add(&feed->base, kind);
    if (event != NULL) {
        event->index = index;
    }
}

/** Opens a block: the next index, recorded as open, and its content block start; NULL once memory has run out. */
static forebay_ir_event *open_block(openai_decode_feed *feed, uint32_t block_kind, uint64_t *index) {
    *index = feed->state.next_block_index++;
    if (!remember(feed, &feed->state.open_blocks, &feed->held->open_blocks, *index, 0)) {
        return NULL;
    }
    forebay_ir_event *start = event_feed_add(&feed->base, FOREBAY_IR_EVENT_CONTENT_BLOCK_START);
    if (start != NULL) {
        start->index = *index;
        start->block_kind = block_kind;
    }
    return start;
}

static void close_open_blocks(openai_decode_feed *feed) {
    for (size_t at = 0; at < feed->state.open_blocks.count; at++) {
        add_indexed(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, feed->state.open_blocks.entries[at].key);
    }
    feed->state.open_blocks.count = 0;
}

static void start_message(openai_decode_feed *feed, const cJSON *frame, const cJSON *delta) {
    if (feed->state.message_started) {
        return;
    }
    feed->state.message_started = 1;
    forebay_ir_event *start = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_START);
    if (start == NULL) {
        return;
    }
    const char *role = wire_string(wire_member(delta, "role"));
    start->id = wire_copy_text(&feed->base.reader, wire_string(wire_member(frame, "id")));
    start->model = wire_copy_text(&feed->base.reader, wire_string(wire_member(frame, "model")));
    start->role = role == NULL ? "assistant" : wire_copy_text(&feed->base.reader, role);
}

/** A text or thinking fragment: its block opened on the first one, then a delta of `delta_kind` holding `text`. */
static void add_fragment(openai_decode_feed *feed, uint32_t block_kind, uint32_t *has_block, uint64_t *block_index,
                         uint32_t delta_kind, const char *text) {
    if (!*has_block) {
        *has_block = 1;
        open_block(feed, block_kind, block_index);
    }
    forebay_ir_event *delta = event_feed_add(&feed->base, delta_kind);
    if (delta != NULL) {
        delta->index = *block_index;
        delta->text = wire_copy_text(&feed->base.reader, text);
    }
}

static void add_arguments(openai_decode_feed *feed, uint64_t block_index, const char *arguments) {
    forebay_ir_event *delta = event_feed_add(&feed->base, FOREBAY_IR_EVENT_TOOL_INPUT_DELTA);
    if (delta != NULL) {
        delta->index = block_index;
        delta->partial_json = wire_copy_text(&feed->base.reader, arguments);
    }
}

static int is_last_call(const openai_decode_feed *feed, uint64_t block_index) {
    const index_map *calls = &feed->state.tool_blocks;
    return calls->count > 0 && calls->entries[calls->count - 1].index == block_index;
}

/**
 * Ends the arguments of the last call of an answer that was cut off, when it has none, as no JSON.
 *
 * @implNote It may have been cut before its first, and would else be read as a call that takes none.
 */
static void end_cut_call(openai_decode_feed *feed) {
    const index_map *calls = &feed->state.tool_blocks;
    if (!feed->state.finished && feed->state.last_call_is_empty && calls->count > 0) {
        feed->state.last_call_is_empty = 0;
        add_arguments(feed, calls->entries[calls->count - 1].index, EVENT_FEED_CUT_ARGUMENTS);
    }
}

/** The block of a tool call's `index`, 0 when absent, opened with the call's id and name on its first fragment. */
static void add_tool_call(openai_decode_feed *feed, const cJSON *call) {
    uint64_t call_index = 0;
    uint64_t block_index = 0;
    wire_integer(wire_member(call, "index"), &call_index);
    const cJSON *function = wire_map(wire_member(call, "function"));
    if (!index_map_find(&feed->state.tool_blocks, call_index, &block_index)) {
        forebay_ir_event *start = open_block(feed, FOREBAY_IR_BLOCK_TOOL_USE, &block_index);
        remember(feed, &feed->state.tool_blocks, &feed->held->tool_blocks, call_index, block_index);
        feed->state.last_call_is_empty = 1;
        if (start != NULL) {
            start->tool_use_id = wire_copy_text(&feed->base.reader, wire_string(wire_member(call, "id")));
            start->tool_name = wire_copy_text(&feed->base.reader, wire_string(wire_member(function, "name")));
        }
    }
    const char *arguments = wire_string(wire_member(function, "arguments"));
    if (arguments != NULL) {
        add_arguments(feed, block_index, arguments);
    }
    if (arguments != NULL && arguments[0] != '\0' && is_last_call(feed, block_index)) {
        feed->state.last_call_is_empty = 0;
    }
}

static void decode_delta(openai_decode_feed *feed, const cJSON *delta) {
    openai_decode_state *state = &feed->state;
    const char *reasoning = wire_string(wire_member(delta, "reasoning_content"));
    if (reasoning != NULL) {
        add_fragment(feed, FOREBAY_IR_BLOCK_THINKING, &state->has_thinking_block, &state->thinking_block_index,
                     FOREBAY_IR_EVENT_THINKING_DELTA, reasoning);
    }
    const char *content = wire_string(wire_member(delta, "content"));
    if (content != NULL) {
        add_fragment(feed, FOREBAY_IR_BLOCK_TEXT, &state->has_text_block, &state->text_block_index,
                     FOREBAY_IR_EVENT_TEXT_DELTA, content);
    }
    const cJSON *calls = wire_list(wire_member(delta, "tool_calls"));
    size_t call_count = wire_map_count(calls);
    const cJSON *call = NULL;
    for (size_t index = 0; index < call_count; index++) {
        call = wire_next_map(calls, call);
        add_tool_call(feed, call);
    }
}

/** An error frame's event: its `type` and `message`, its other members kept in `extensions`. */
static void add_error(openai_decode_feed *feed, const cJSON *error) {
    forebay_ir_event *event = event_feed_add(&feed->base, FOREBAY_IR_EVENT_ERROR);
    if (event == NULL) {
        return;
    }
    event->error_type = wire_copy_text(&feed->base.reader, wire_string(wire_member(error, "type")));
    event->message = wire_copy_text(&feed->base.reader, wire_string(wire_member(error, "message")));
    wire_extension_list extensions;
    wire_extensions_begin(&feed->base.reader, &extensions, 0, (size_t)cJSON_GetArraySize(error));
    wire_extensions_put_unconsumed(&feed->base.reader, &extensions, error, WIRE_KEYS_OF(ERROR_CONSUMED));
    event->extensions = wire_extensions_finish(&feed->base.reader, &extensions);
}

/** Whether a delta carries content: reasoning, text or a tool call. */
static int has_content(const cJSON *delta) {
    return wire_string(wire_member(delta, "reasoning_content")) != NULL ||
           wire_string(wire_member(delta, "content")) != NULL ||
           wire_map_count(wire_list(wire_member(delta, "tool_calls"))) > 0;
}

/** Keeps the JSON text of a usage the message delta will carry, in place of one kept before; 0 out of memory. */
static int keep_usage(openai_decode_feed *feed, const cJSON *usage) {
    char *text = spisor_json_stringify(usage);
    if (text == NULL) {
        return 0;
    }
    if (feed->state.pending_usage != feed->held->pending_usage) {
        spisor_memory_release(feed->state.pending_usage);
    }
    feed->state.pending_usage = text;
    return 1;
}

static void read_usage(openai_decode_feed *feed, const cJSON *frame) {
    const cJSON *wire = wire_member(frame, "usage");
    if (openai_decode_usage(&feed->base.reader, wire, &feed->base.refused) != NULL && !keep_usage(feed, wire)) {
        feed->base.reader.out_of_memory = 1;
    }
}

/** Whether a frame holds a choice other than the first, by an `index` that is not 0 or by a second item. */
static int has_other_choice(const cJSON *choices) {
    if (cJSON_GetArraySize(choices) > 1) {
        return 1;
    }
    uint64_t index = 0;
    return wire_integer(wire_member(wire_map(cJSON_GetArrayItem(choices, 0)), "index"), &index) && index != 0;
}

/**
 * A frame's events.
 *
 * @implNote Content after the finish reason is an error rather than a new block or a delta to the closed one: a
 * finished choice has nothing more to say, so whatever follows is a broken stream, and is not guessed at.
 */
static void decode_frame(openai_decode_feed *feed, const cJSON *frame) {
    const cJSON *error = wire_map(wire_member(frame, "error"));
    if (error != NULL) {
        end_cut_call(feed);
        add_error(feed, error);
        return;
    }
    const cJSON *choices = wire_list(wire_member(frame, "choices"));
    if (has_other_choice(choices)) {
        start_message(feed, frame, NULL);
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, OTHER_CHOICE);
        return;
    }
    const cJSON *choice = wire_map(cJSON_GetArrayItem(choices, 0));
    const cJSON *delta = wire_map(wire_member(choice, "delta"));
    start_message(feed, frame, delta);
    if (feed->state.finished && has_content(delta)) {
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, EVENT_FEED_CONTENT_AFTER_FINISH);
    } else if (delta != NULL) {
        decode_delta(feed, delta);
    }
    const char *finish_reason = wire_string(wire_member(choice, "finish_reason"));
    if (finish_reason != NULL) {
        if (openai_is_cut_for(finish_reason)) {
            end_cut_call(feed);
        }
        close_open_blocks(feed);
        feed->state.finished = 1;
        feed->state.pending_stop_reason = openai_stop_reason_to_ir(finish_reason);
    }
    read_usage(feed, frame);
}

/** The usage the message delta carries, read again from its kept text into this feed's storage; NULL for none. */
static const forebay_ir_usage *pending_usage(openai_decode_feed *feed) {
    const char *text = feed->state.pending_usage;
    if (text == NULL) {
        return NULL;
    }
    cJSON *wire = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &wire,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    const wire_refusal_reason *refused = NULL;
    const forebay_ir_usage *usage = openai_decode_usage(&feed->base.reader, wire, &refused);
    feed->base.reader.out_of_memory |= out_of_memory;
    cJSON_Delete(wire);
    return usage;
}

/**
 * The end of the stream: the open blocks closed and the message delta written, once, then the message stop.
 *
 * @implNote The message delta waits for `[DONE]` rather than the finish reason, since a stream asked to include usage
 * sends it in a frame of no choices after the one holding the finish reason.
 */
static void finish_message(openai_decode_feed *feed) {
    if (!feed->state.message_delta_sent) {
        feed->state.message_delta_sent = 1;
        close_open_blocks(feed);
        const forebay_ir_usage *usage = pending_usage(feed);
        forebay_ir_event *delta = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_DELTA);
        if (delta != NULL) {
            delta->stop_reason = feed->state.pending_stop_reason;
            delta->usage = usage;
        }
    }
    event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_STOP);
}

void openai_decode_payload(openai_decode_feed *feed, const char *payload, size_t length) {
    if (feed->state.ended) {
        return;
    }
    if (length == sizeof DONE_PAYLOAD - 1 && memcmp(payload, DONE_PAYLOAD, length) == 0) {
        if (feed->state.message_started) {
            finish_message(feed);
        } else {
            event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, DONE_BEFORE_MESSAGE);
        }
        feed->state.ended = 1;
        return;
    }
    cJSON *frame = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)payload, length, &frame,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    feed->base.reader.out_of_memory |= out_of_memory;
    if (cJSON_IsObject(frame)) {
        decode_frame(feed, frame);
    }
    cJSON_Delete(frame);
}

void openai_decode_end(openai_decode_feed *feed) {
    if (feed->state.ended) {
        return;
    }
    feed->state.ended = 1;
    if (feed->state.finished) {
        finish_message(feed);
    } else {
        end_cut_call(feed);
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, EVENT_FEED_ENDED_BEFORE_FINISH);
    }
}

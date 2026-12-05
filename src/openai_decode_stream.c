#include <string.h>

#include "openai_codec.h"
#include "openai_stream.h"
#include "spisor/json_kind.h"
#include "wire_read.h"

static const char DONE_PAYLOAD[] = "[DONE]";

static const char *const ERROR_CONSUMED[] = {"type", "message"};

/** The next event of the feed, zeroed, of `kind`; NULL once memory has run out. */
static forebay_ir_event *add_event(openai_decode_feed *feed, uint32_t kind) {
    forebay_ir_event event;
    memset(&event, 0, sizeof event);
    event.kind = kind;
    if (feed->reader.out_of_memory || !byte_buffer_append(&feed->events, &event, sizeof event)) {
        feed->reader.out_of_memory = 1;
        return NULL;
    }
    return (forebay_ir_event *)(feed->events.bytes + feed->events.length - sizeof event);
}

static void add_indexed(openai_decode_feed *feed, uint32_t kind, uint64_t index) {
    forebay_ir_event *event = add_event(feed, kind);
    if (event != NULL) {
        event->index = index;
    }
}

/** Opens a block: the next index, recorded as open, and its content block start; NULL once memory has run out. */
static forebay_ir_event *open_block(openai_decode_feed *feed, uint32_t block_kind, uint64_t *index) {
    *index = feed->state.next_block_index++;
    if (!index_map_put(&feed->state.open_blocks, &feed->held->open_blocks, *index, 0)) {
        feed->reader.out_of_memory = 1;
        return NULL;
    }
    forebay_ir_event *start = add_event(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_START);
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
    forebay_ir_event *start = add_event(feed, FOREBAY_IR_EVENT_MESSAGE_START);
    if (start == NULL) {
        return;
    }
    const char *role = wire_string(wire_member(delta, "role"));
    start->id = wire_copy_text(&feed->reader, wire_string(wire_member(frame, "id")));
    start->model = wire_copy_text(&feed->reader, wire_string(wire_member(frame, "model")));
    start->role = role == NULL ? "assistant" : wire_copy_text(&feed->reader, role);
}

/** A text or thinking fragment: its block opened on the first one, then a delta of `delta_kind` holding `text`. */
static void add_fragment(openai_decode_feed *feed, uint32_t block_kind, uint32_t *has_block, uint64_t *block_index,
                         uint32_t delta_kind, const char *text) {
    if (!*has_block) {
        *has_block = 1;
        open_block(feed, block_kind, block_index);
    }
    forebay_ir_event *delta = add_event(feed, delta_kind);
    if (delta != NULL) {
        delta->index = *block_index;
        delta->text = wire_copy_text(&feed->reader, text);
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
        if (!index_map_put(&feed->state.tool_blocks, &feed->held->tool_blocks, call_index, block_index)) {
            feed->reader.out_of_memory = 1;
        }
        if (start != NULL) {
            start->tool_use_id = wire_copy_text(&feed->reader, wire_string(wire_member(call, "id")));
            start->tool_name = wire_copy_text(&feed->reader, wire_string(wire_member(function, "name")));
        }
    }
    const char *arguments = wire_string(wire_member(function, "arguments"));
    if (arguments != NULL) {
        forebay_ir_event *delta = add_event(feed, FOREBAY_IR_EVENT_TOOL_INPUT_DELTA);
        if (delta != NULL) {
            delta->index = block_index;
            delta->partial_json = wire_copy_text(&feed->reader, arguments);
        }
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
    forebay_ir_event *event = add_event(feed, FOREBAY_IR_EVENT_ERROR);
    if (event == NULL) {
        return;
    }
    event->error_type = wire_copy_text(&feed->reader, wire_string(wire_member(error, "type")));
    event->message = wire_copy_text(&feed->reader, wire_string(wire_member(error, "message")));
    wire_extension_list extensions;
    wire_extensions_begin(&feed->reader, &extensions, 0, (size_t)cJSON_GetArraySize(error));
    wire_extensions_put_unconsumed(&feed->reader, &extensions, error, WIRE_KEYS_OF(ERROR_CONSUMED));
    event->extensions = wire_extensions_finish(&feed->reader, &extensions);
}

static void decode_frame(openai_decode_feed *feed, const cJSON *frame) {
    const cJSON *error = wire_map(wire_member(frame, "error"));
    if (error != NULL) {
        add_error(feed, error);
        return;
    }
    const cJSON *choice = wire_map(cJSON_GetArrayItem(wire_list(wire_member(frame, "choices")), 0));
    const cJSON *delta = wire_map(wire_member(choice, "delta"));
    start_message(feed, frame, delta);
    if (delta != NULL) {
        decode_delta(feed, delta);
    }
    const char *finish_reason = wire_string(wire_member(choice, "finish_reason"));
    if (finish_reason != NULL) {
        close_open_blocks(feed);
        feed->state.pending_stop_reason = openai_stop_reason_to_ir(finish_reason);
    }
    const forebay_ir_usage *usage = openai_decode_usage(&feed->reader, wire_member(frame, "usage"));
    if (usage != NULL) {
        feed->state.pending_usage = *usage;
        feed->state.has_pending_usage = 1;
    }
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
        forebay_ir_event *delta = add_event(feed, FOREBAY_IR_EVENT_MESSAGE_DELTA);
        forebay_ir_usage *usage =
            feed->state.has_pending_usage ? wire_take(&feed->reader, 1, sizeof *usage) : NULL;
        if (usage != NULL) {
            *usage = feed->state.pending_usage;
        }
        if (delta != NULL) {
            delta->stop_reason = feed->state.pending_stop_reason;
            delta->usage = usage;
        }
    }
    add_event(feed, FOREBAY_IR_EVENT_MESSAGE_STOP);
}

void openai_decode_payload(openai_decode_feed *feed, const char *payload, size_t length) {
    if (length == sizeof DONE_PAYLOAD - 1 && memcmp(payload, DONE_PAYLOAD, length) == 0) {
        finish_message(feed);
        return;
    }
    int out_of_memory = 0;
    cJSON *frame = spisor_parse_json_reporting((const uint8_t *)payload, length, &out_of_memory);
    feed->reader.out_of_memory |= out_of_memory;
    if (cJSON_IsObject(frame)) {
        decode_frame(feed, frame);
    }
    cJSON_Delete(frame);
}

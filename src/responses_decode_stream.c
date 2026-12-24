#include <string.h>

#include "naula/json.h"
#include "responses_stream.h"
#include "wire_read.h"

static const wire_refusal_reason TOO_MANY_PIECES = {
    "the stream has more than 4096 pieces of content in one answer, which no answer has",
    "ask again, or ask another server: this one's streams do not end"};

/** What ends the arguments of a call that was cut off: no JSON, whatever came before it, so nobody takes it for whole. */
static const char CUT_ARGUMENTS[] = "{";

/** The bits of a place below its item's number, which hold the part within the item. */
#define PART_BITS 24u

/** The place of a part of an item, by which its block is known. */
static uint64_t place_of(uint64_t item, uint64_t part) {
    return (item << PART_BITS) | part;
}

static uint64_t count_member(const cJSON *frame, const char *key) {
    uint64_t count = 0;
    wire_integer(wire_member(frame, key), &count);
    return count;
}

static void remember(responses_decode_feed *feed, index_map *map, const index_map *held, uint64_t key,
                     uint64_t index) {
    if (map->count >= INDEX_MAP_MOST_OF_A_STREAM) {
        feed->base.refused = &TOO_MANY_PIECES;
    } else if (!index_map_put(map, held, key, index)) {
        feed->base.reader.out_of_memory = 1;
    }
}

static int is_among(const index_map *map, uint64_t key) {
    uint64_t index = 0;
    return index_map_find(map, key, &index);
}

static forebay_ir_event *add_at(responses_decode_feed *feed, uint32_t kind, uint64_t index) {
    forebay_ir_event *event = event_feed_add(&feed->base, kind);
    if (event != NULL) {
        event->index = index;
    }
    return event;
}

/** Opens the block of a place with the next index; its content block start, NULL once memory has run out. */
static forebay_ir_event *open_block(responses_decode_feed *feed, uint32_t block_kind, uint64_t place) {
    uint64_t index = feed->state.next_block_index++;
    remember(feed, &feed->state.blocks, &feed->held->blocks, place, index);
    forebay_ir_event *start = add_at(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_START, index);
    if (start != NULL) {
        start->block_kind = block_kind;
    }
    return start;
}

static void close_block(responses_decode_feed *feed, uint64_t index) {
    if (!is_among(&feed->state.closed, index)) {
        remember(feed, &feed->state.closed, &feed->held->closed, index, 0);
        add_at(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, index);
    }
}

/** Closes the open blocks of an item, or of every one when `all` is 1. */
static void close_blocks(responses_decode_feed *feed, uint64_t item, int all) {
    for (size_t at = 0; at < feed->state.blocks.count; at++) {
        const index_entry block = feed->state.blocks.entries[at];
        if (all || block.key >> PART_BITS == item) {
            close_block(feed, block.index);
        }
    }
}

/** The index of a place's block, opened when it is not. */
static uint64_t block_at(responses_decode_feed *feed, uint32_t block_kind, uint64_t place) {
    uint64_t index = feed->state.next_block_index;
    if (!index_map_find(&feed->state.blocks, place, &index)) {
        open_block(feed, block_kind, place);
    }
    return index;
}

static void add_text(responses_decode_feed *feed, uint32_t block_kind, uint64_t place, const char *text) {
    uint32_t kind =
        block_kind == FOREBAY_IR_BLOCK_THINKING ? FOREBAY_IR_EVENT_THINKING_DELTA : FOREBAY_IR_EVENT_TEXT_DELTA;
    forebay_ir_event *delta = add_at(feed, kind, block_at(feed, block_kind, place));
    if (delta != NULL) {
        delta->text = wire_copy_text(&feed->base.reader, text);
    }
}

static void add_signature(responses_decode_feed *feed, uint64_t index, const char *signature) {
    forebay_ir_event *event = signature == NULL ? NULL : add_at(feed, FOREBAY_IR_EVENT_THINKING_SIGNATURE, index);
    if (event != NULL) {
        event->signature = signature;
    }
}

static void start_message(responses_decode_feed *feed, const cJSON *response) {
    if (feed->state.message_started) {
        return;
    }
    feed->state.message_started = 1;
    forebay_ir_event *start = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_START);
    if (start != NULL) {
        start->id = wire_copy_text(&feed->base.reader, wire_string(wire_member(response, "id")));
        start->model = wire_copy_text(&feed->base.reader, wire_string(wire_member(response, "model")));
        start->role = "assistant";
    }
}

/** A piece of a thinking text, set apart from the text before it when it begins another of the same item. */
static void add_thought(responses_decode_feed *feed, uint64_t item, uint64_t part, const char *text) {
    responses_decode_state *state = &feed->state;
    if (state->has_thought && state->thought_item == item && state->thought_part != part) {
        add_text(feed, FOREBAY_IR_BLOCK_THINKING, place_of(item, 0), RESPONSES_TEXT_BREAK);
    }
    state->has_thought = 1;
    state->thought_item = item;
    state->thought_part = part;
    add_text(feed, FOREBAY_IR_BLOCK_THINKING, place_of(item, 0), text);
}

static void add_arguments(responses_decode_feed *feed, uint64_t item, const char *arguments) {
    uint64_t index = 0;
    if (!index_map_find(&feed->state.blocks, place_of(item, 0), &index)) {
        return;
    }
    if (!is_among(&feed->state.written, item)) {
        remember(feed, &feed->state.written, &feed->held->written, item, 0);
    }
    forebay_ir_event *delta = add_at(feed, FOREBAY_IR_EVENT_TOOL_INPUT_DELTA, index);
    if (delta != NULL) {
        delta->partial_json = wire_copy_text(&feed->base.reader, arguments);
    }
}

static void open_call(responses_decode_feed *feed, uint64_t item, const cJSON *call) {
    if (is_among(&feed->state.blocks, place_of(item, 0))) {
        return;
    }
    feed->state.calls_a_tool = 1;
    remember(feed, &feed->state.calls, &feed->held->calls, item, feed->state.next_block_index);
    forebay_ir_event *start = open_block(feed, FOREBAY_IR_BLOCK_TOOL_USE, place_of(item, 0));
    if (start != NULL) {
        start->tool_use_id = wire_copy_text(&feed->base.reader, wire_string(wire_member(call, "call_id")));
        start->tool_name = wire_copy_text(&feed->base.reader, wire_string(wire_member(call, "name")));
    }
}

/** An empty thinking block holding a message's note, before the message's first text; nothing for one without. */
static void note_message(responses_decode_feed *feed, const cJSON *message) {
    const char *note = responses_message_note(&feed->base.reader, message, feed->origin);
    if (note == NULL) {
        return;
    }
    uint64_t index = feed->state.next_block_index++;
    forebay_ir_event *start = add_at(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_START, index);
    if (start != NULL) {
        start->block_kind = FOREBAY_IR_BLOCK_THINKING;
    }
    add_signature(feed, index, note);
    add_at(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, index);
}

static void begin_item(responses_decode_feed *feed, uint64_t number, const cJSON *item) {
    if (responses_is_type(item, "function_call")) {
        open_call(feed, number, item);
    } else if (responses_is_type(item, "message")) {
        note_message(feed, item);
    }
}

static void end_reasoning(responses_decode_feed *feed, uint64_t number, const cJSON *item) {
    wire_reader *reader = &feed->base.reader;
    const char *note = responses_reasoning_note(reader, item, feed->origin);
    int is_open = is_among(&feed->state.blocks, place_of(number, 0));
    const char *text = is_open ? "" : responses_reasoning_text(reader, item);
    if (text != NULL && text[0] != '\0') {
        add_text(feed, FOREBAY_IR_BLOCK_THINKING, place_of(number, 0), text);
    }
    if (note != NULL) {
        add_signature(feed, block_at(feed, FOREBAY_IR_BLOCK_THINKING, place_of(number, 0)), note);
    }
}

static void end_message_item(responses_decode_feed *feed, uint64_t number, const cJSON *item) {
    uint64_t part_number = 0;
    const cJSON *part = NULL;
    cJSON_ArrayForEach(part, wire_list(wire_member(item, "content"))) {
        const char *text = responses_part_text(part);
        uint64_t place = place_of(number, part_number++);
        if (text != NULL && !is_among(&feed->state.blocks, place)) {
            add_text(feed, FOREBAY_IR_BLOCK_TEXT, place, text);
        }
    }
}

static void end_arguments(responses_decode_feed *feed, uint64_t number, const cJSON *item) {
    const char *arguments = wire_string_or_empty(wire_member(item, "arguments"));
    const char *status = wire_string(wire_member(item, "status"));
    int is_cut = status != NULL && strcmp(status, "incomplete") == 0;
    if (!is_among(&feed->state.written, number) && (!is_cut || arguments[0] != '\0')) {
        add_arguments(feed, number, arguments);
    }
    if (is_cut) {
        add_arguments(feed, number, CUT_ARGUMENTS);
    }
}

/** Ends the arguments of the calls the answer was cut off in, whose items never ended. */
static void end_cut_calls(responses_decode_feed *feed) {
    for (size_t at = 0; at < feed->state.calls.count; at++) {
        const index_entry call = feed->state.calls.entries[at];
        if (!is_among(&feed->state.closed, call.index)) {
            add_arguments(feed, call.key, CUT_ARGUMENTS);
        }
    }
}

/** Ends an item, giving what no delta did, and closes its blocks. */
static void end_item(responses_decode_feed *feed, uint64_t number, const cJSON *item) {
    if (responses_is_type(item, "reasoning")) {
        end_reasoning(feed, number, item);
    } else if (responses_is_type(item, "message")) {
        end_message_item(feed, number, item);
    } else if (responses_is_type(item, "function_call")) {
        open_call(feed, number, item);
        end_arguments(feed, number, item);
    }
    close_blocks(feed, number, 0);
}

static void end_message(responses_decode_feed *feed, const cJSON *response) {
    end_cut_calls(feed);
    close_blocks(feed, 0, 1);
    const forebay_ir_usage *usage =
        responses_decode_usage(&feed->base.reader, wire_member(response, "usage"), &feed->base.refused);
    forebay_ir_event *delta = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_DELTA);
    if (delta != NULL) {
        delta->stop_reason = responses_stop_reason_of(response, feed->state.calls_a_tool != 0);
        delta->usage = usage;
    }
    event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_STOP);
    feed->state.ended = 1;
}

/** Ends the stream with the vendor's error, its `code` the type, or its `type` when it has no code. */
static void end_in_error(responses_decode_feed *feed, const cJSON *error) {
    forebay_ir_event *event = event_feed_add(&feed->base, FOREBAY_IR_EVENT_ERROR);
    feed->state.ended = 1;
    if (event != NULL) {
        const char *code = wire_string(wire_member(error, "code"));
        const char *message = wire_string(wire_member(error, "message"));
        code = code == NULL ? wire_string(wire_member(error, "type")) : code;
        event->error_type = wire_copy_text(&feed->base.reader, code);
        event->message =
            wire_copy_text(&feed->base.reader, message == NULL ? "the vendor gave no reason for the error" : message);
    }
}

/** Reads a delta, which names its item and part; nothing for any other frame. */
static void read_delta(responses_decode_feed *feed, const cJSON *frame) {
    uint64_t item = count_member(frame, "output_index");
    const char *delta = wire_string(wire_member(frame, "delta"));
    if (delta == NULL) {
        return;
    }
    if (responses_is_type(frame, "response.output_text.delta") || responses_is_type(frame, "response.refusal.delta")) {
        add_text(feed, FOREBAY_IR_BLOCK_TEXT, place_of(item, count_member(frame, "content_index")), delta);
    } else if (responses_is_type(frame, "response.reasoning_summary_text.delta")) {
        add_thought(feed, item, count_member(frame, "summary_index"), delta);
    } else if (responses_is_type(frame, "response.reasoning_text.delta")) {
        add_thought(feed, item, count_member(frame, "content_index"), delta);
    } else if (responses_is_type(frame, "response.function_call_arguments.delta")) {
        add_arguments(feed, item, delta);
    }
}

static void decode_frame(responses_decode_feed *feed, const cJSON *frame) {
    const cJSON *response = wire_map(wire_member(frame, "response"));
    const cJSON *item = wire_map(wire_member(frame, "item"));
    if (responses_is_type(frame, "error")) {
        const cJSON *nested = wire_map(wire_member(frame, "error"));
        end_in_error(feed, nested == NULL ? frame : nested);
        return;
    }
    if (responses_is_type(frame, "response.failed")) {
        end_in_error(feed, wire_member(response, "error"));
        return;
    }
    if (response == NULL && item == NULL && wire_string(wire_member(frame, "delta")) == NULL) {
        return;
    }
    start_message(feed, response);
    if (responses_is_type(frame, "response.completed") || responses_is_type(frame, "response.incomplete")) {
        end_message(feed, response);
    } else if (responses_is_type(frame, "response.output_item.added")) {
        begin_item(feed, count_member(frame, "output_index"), item);
    } else if (responses_is_type(frame, "response.output_item.done")) {
        end_item(feed, count_member(frame, "output_index"), item);
    } else {
        read_delta(feed, frame);
    }
}

void responses_decode_payload(responses_decode_feed *feed, const char *payload, size_t length) {
    cJSON *frame = NULL;
    const char *reason = NULL;
    if (feed->state.ended) {
        return;
    }
    feed->base.reader.out_of_memory |= naula_json_parse_keeping_last_value((const uint8_t *)payload, length, &frame,
                                                                           &reason) == NAULA_OUT_OF_MEMORY;
    if (wire_string(wire_member(wire_map(frame), "type")) != NULL) {
        decode_frame(feed, frame);
    }
    cJSON_Delete(frame);
}

void responses_decode_end(responses_decode_feed *feed) {
    if (!feed->state.ended) {
        feed->state.ended = 1;
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, EVENT_FEED_ENDED_BEFORE_FINISH);
    }
}

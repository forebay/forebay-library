#include <string.h>

#include "openai_codec.h"
#include "openai_stream.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"
#include "usage_map.h"

static const char DATA_PREFIX[] = "data: ";
static const char FRAME_END[] = "\n\n";
static const char DONE_FRAME[] = "data: [DONE]\n\n";

static int append_text(byte_buffer *text, const char *bytes) {
    return byte_buffer_append(text, bytes, strlen(bytes));
}

/** Appends one frame holding the JSON of `data`, which it deletes; the writer's status, or OUT_OF_MEMORY. */
static spisor_status append_frame(openai_encode_feed *feed, const wire_writer *writer, cJSON *data) {
    if (writer->status != SPISOR_OK) {
        cJSON_Delete(data);
        return writer->status;
    }
    char *json = spisor_json_stringify(data);
    cJSON_Delete(data);
    int appended = json != NULL && append_text(&feed->text, DATA_PREFIX) && append_text(&feed->text, json) &&
                   append_text(&feed->text, FRAME_END);
    spisor_memory_release(json);
    return appended ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** A chat completion chunk of the stream's id and model whose first choice holds `delta`, which it consumes. */
static cJSON *chunk_of(wire_writer *writer, const openai_encode_feed *feed, cJSON *delta, const char *finish_reason,
                       const forebay_ir_usage *usage) {
    cJSON *choice = wire_new_object(writer);
    wire_set_count(writer, choice, "index", 0);
    wire_set(writer, choice, "delta", delta);
    wire_set_text_or_null(writer, choice, "finish_reason", finish_reason);
    cJSON *choices = wire_new_array(writer);
    wire_append(writer, choices, choice);
    cJSON *chunk = wire_new_object(writer);
    wire_set_text_or_null(writer, chunk, "id", feed->state.id);
    wire_set_text_or_null(writer, chunk, "model", feed->state.model);
    wire_set(writer, chunk, "choices", choices);
    if (usage != NULL) {
        wire_set(writer, chunk, "usage", openai_encode_usage(writer, usage));
    }
    return chunk;
}

/** A delta of one member, `key`, holding `text` or null. */
static cJSON *text_delta(wire_writer *writer, const char *key, const char *text) {
    cJSON *delta = wire_new_object(writer);
    wire_set_text_or_null(writer, delta, key, text);
    return delta;
}

/** A delta of one tool call, which it consumes. */
static cJSON *tool_call_delta(wire_writer *writer, cJSON *call) {
    cJSON *calls = wire_new_array(writer);
    wire_append(writer, calls, call);
    cJSON *delta = wire_new_object(writer);
    wire_set(writer, delta, "tool_calls", calls);
    return delta;
}

/** Replaces the copy's text `*field` with a copy of `text`, freeing a text the copy took before; 0 out of memory. */
static int take_text(char **field, char *const *held, const char *text) {
    char *taken = NULL;
    if (text != NULL && (taken = spisor_memory_duplicate_text(text)) == NULL) {
        return 0;
    }
    if (*field != *held) {
        spisor_memory_release(*field);
    }
    *field = taken;
    return 1;
}

/** The call number of a tool use block's index, the next one taken on its first sight; 0 out of memory. */
static int call_number_of(openai_encode_feed *feed, uint64_t block_index, uint64_t *number) {
    if (index_map_find(&feed->state.tool_calls, block_index, number)) {
        return 1;
    }
    *number = feed->state.next_tool_call;
    if (!index_map_put(&feed->state.tool_calls, &feed->held->tool_calls, block_index, *number)) {
        return 0;
    }
    feed->state.next_tool_call++;
    return 1;
}

static cJSON *tool_start_delta(wire_writer *writer, const forebay_ir_event *event, uint64_t number) {
    cJSON *function = wire_new_object(writer);
    wire_set_text_or_null(writer, function, "name", event->tool_name);
    wire_set_text(writer, function, "arguments", "");
    cJSON *call = wire_new_object(writer);
    wire_set_count(writer, call, "index", number);
    wire_set_text_or_null(writer, call, "id", event->tool_use_id);
    wire_set_text(writer, call, "type", "function");
    wire_set(writer, call, "function", function);
    return tool_call_delta(writer, call);
}

static cJSON *tool_input_delta(wire_writer *writer, const forebay_ir_event *event, uint64_t number) {
    cJSON *function = wire_new_object(writer);
    wire_set_text_or_null(writer, function, "arguments", event->partial_json);
    cJSON *call = wire_new_object(writer);
    wire_set_count(writer, call, "index", number);
    wire_set(writer, call, "function", function);
    return tool_call_delta(writer, call);
}

static cJSON *error_data(wire_writer *writer, const forebay_ir_event *event) {
    cJSON *error = wire_new_object(writer);
    wire_set_text_or_null(writer, error, "message", event->message);
    wire_set_text_or_null(writer, error, "type", event->error_type);
    wire_set_extensions(writer, error, event->extensions, OPENAI_EXTENSION_EXTRA);
    cJSON *data = wire_new_object(writer);
    wire_set(writer, data, "error", error);
    return data;
}

static spisor_status encode_tool_event(openai_encode_feed *feed, const forebay_ir_event *event,
                                       wire_writer *writer) {
    uint64_t number = 0;
    if (!call_number_of(feed, event->index, &number)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    cJSON *delta = event->kind == FOREBAY_IR_EVENT_TOOL_INPUT_DELTA ? tool_input_delta(writer, event, number)
                                                                    : tool_start_delta(writer, event, number);
    return append_frame(feed, writer, chunk_of(writer, feed, delta, NULL, NULL));
}

static spisor_status encode_message_start(openai_encode_feed *feed, const forebay_ir_event *event,
                                          wire_writer *writer) {
    if (!take_text(&feed->state.id, &feed->held->id, event->id) ||
        !take_text(&feed->state.model, &feed->held->model, event->model)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (event->usage != NULL) {
        usage_copy(&feed->state.start_usage, event->usage);
        feed->state.start_usage.extensions = NULL;
    }
    cJSON *delta = text_delta(writer, "role", event->role == NULL ? "assistant" : event->role);
    return append_frame(feed, writer, chunk_of(writer, feed, delta, NULL, NULL));
}

static spisor_status encode_message_delta(openai_encode_feed *feed, const forebay_ir_event *event,
                                          wire_writer *writer) {
    const char *finish_reason = event->stop_reason == NULL ? "stop" : openai_stop_reason_to_wire(event->stop_reason);
    forebay_ir_usage usage;
    usage_merge(&usage, &feed->state.start_usage, event->usage == NULL ? &feed->state.start_usage : event->usage);
    int has_usage = event->usage != NULL || usage_is_counted(&usage);
    return append_frame(feed, writer,
                        chunk_of(writer, feed, wire_new_object(writer), finish_reason, has_usage ? &usage : NULL));
}

static int is_tool_use_start(const forebay_ir_event *event) {
    return event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_START && event->block_kind == FOREBAY_IR_BLOCK_TOOL_USE;
}

spisor_status openai_encode_event(openai_encode_feed *feed, const forebay_ir_event *event, wire_writer *writer) {
    switch (event->kind) {
    case FOREBAY_IR_EVENT_MESSAGE_START:
        return encode_message_start(feed, event, writer);
    case FOREBAY_IR_EVENT_TEXT_DELTA:
        return append_frame(feed, writer, chunk_of(writer, feed, text_delta(writer, "content", event->text), NULL,
                                                   NULL));
    case FOREBAY_IR_EVENT_THINKING_DELTA:
        return append_frame(
            feed, writer, chunk_of(writer, feed, text_delta(writer, "reasoning_content", event->text), NULL, NULL));
    case FOREBAY_IR_EVENT_TOOL_INPUT_DELTA:
        return encode_tool_event(feed, event, writer);
    case FOREBAY_IR_EVENT_MESSAGE_DELTA:
        return encode_message_delta(feed, event, writer);
    case FOREBAY_IR_EVENT_MESSAGE_STOP:
        return append_text(&feed->text, DONE_FRAME) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    case FOREBAY_IR_EVENT_ERROR:
        return append_frame(feed, writer, error_data(writer, event));
    default:
        return is_tool_use_start(event) ? encode_tool_event(feed, event, writer) : SPISOR_OK;
    }
}

void openai_encode_settle(openai_encode_state *held, openai_encode_state *copy, int keep) {
    char **held_texts[] = {&held->id, &held->model};
    char **copy_texts[] = {&copy->id, &copy->model};
    for (size_t index = 0; index < 2; index++) {
        if (*copy_texts[index] != *held_texts[index]) {
            spisor_memory_release(keep ? *held_texts[index] : *copy_texts[index]);
        }
    }
    index_map_settle(&held->tool_calls, &copy->tool_calls, keep);
    if (keep) {
        index_map tool_calls = held->tool_calls;
        *held = *copy;
        held->tool_calls = tool_calls;
    }
}

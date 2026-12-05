#include <string.h>

#include "gemini_stream.h"
#include "spisor/allocation.h"
#include "spisor/json_kind.h"
#include "spisor/json_value.h"
#include "spisor/json_write.h"
#include "wire_refusal.h"

static const char DATA_PREFIX[] = "data: ";
static const char FRAME_END[] = "\n\n";

/** A copy of `text` into `*copy`, NULL for NULL; 0 when memory runs out. */
static int copy_text(const char *text, char **copy) {
    *copy = text == NULL ? NULL : spisor_memory_duplicate_text(text);
    return text == NULL || *copy != NULL;
}

int gemini_encode_state_copy(const gemini_encode_state *state, gemini_encode_state *copy) {
    *copy = (gemini_encode_state){NULL, NULL, state->tool_open, NULL, NULL, state->tool_args_absent,
                                  NULL, NULL, {NULL, 0, 0}};
    int copied = copy_text(state->id, &copy->id) && copy_text(state->model, &copy->model) &&
                 copy_text(state->tool_id, &copy->tool_id) && copy_text(state->tool_name, &copy->tool_name) &&
                 copy_text(state->tool_part_extra, &copy->tool_part_extra) &&
                 copy_text(state->tool_inner_extra, &copy->tool_inner_extra) &&
                 byte_buffer_append(&copy->tool_input, state->tool_input.bytes, state->tool_input.length);
    if (!copied) {
        gemini_encode_state_release(copy);
    }
    return copied;
}

void gemini_encode_state_release(gemini_encode_state *state) {
    spisor_memory_release(state->id);
    spisor_memory_release(state->model);
    spisor_memory_release(state->tool_id);
    spisor_memory_release(state->tool_name);
    spisor_memory_release(state->tool_part_extra);
    spisor_memory_release(state->tool_inner_extra);
    spisor_memory_release(state->tool_input.bytes);
    *state = (gemini_encode_state){NULL, NULL, 0, NULL, NULL, 0, NULL, NULL, {NULL, 0, 0}};
}

/** Replaces an owned text with a copy of `text`; 0 when memory runs out, the text unchanged. */
static int replace_text(char **field, const char *text) {
    char *copy = NULL;
    if (!copy_text(text, &copy)) {
        return 0;
    }
    spisor_memory_release(*field);
    *field = copy;
    return 1;
}

/** Replaces an owned text with the JSON of a value, NULL for none; 0 when memory runs out. */
static int replace_with_json(char **field, const spisor_value *value) {
    cJSON *json = NULL;
    if (value != NULL && spisor_json_of_value(value, &json) != SPISOR_OK) {
        return 0;
    }
    char *text = json == NULL ? NULL : spisor_json_stringify(json);
    cJSON_Delete(json);
    if (json != NULL && text == NULL) {
        return 0;
    }
    spisor_memory_release(*field);
    *field = text;
    return 1;
}

static spisor_status append_text(gemini_encode_feed *feed, const char *text) {
    return byte_buffer_append(&feed->text, text, strlen(text)) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** Appends one frame holding the JSON of `data`, which it deletes; the writer's status, or OUT_OF_MEMORY. */
static spisor_status append_frame(gemini_encode_feed *feed, const wire_writer *writer, cJSON *data) {
    if (writer->status != SPISOR_OK) {
        cJSON_Delete(data);
        return writer->status;
    }
    char *json = spisor_json_stringify(data);
    cJSON_Delete(data);
    spisor_status status = json == NULL ? SPISOR_OUT_OF_MEMORY : append_text(feed, DATA_PREFIX);
    if (status == SPISOR_OK) {
        status = append_text(feed, json);
    }
    if (status == SPISOR_OK) {
        status = append_text(feed, FRAME_END);
    }
    spisor_memory_release(json);
    return status;
}

/** A chunk of the stream's id and model whose first candidate holds `parts`, which it consumes. */
static cJSON *chunk_of(wire_writer *writer, const gemini_encode_feed *feed, cJSON *parts, const spisor_value *finish,
                       const char *mapped_finish) {
    cJSON *content = wire_new_object(writer);
    wire_set_text(writer, content, "role", "model");
    wire_set(writer, content, "parts", parts);
    cJSON *candidate = wire_new_object(writer);
    wire_set(writer, candidate, "content", content);
    if (finish != NULL) {
        wire_set_value(writer, candidate, "finishReason", finish, GEMINI_EXTENSION_FINISH_REASON_RAW);
    } else if (mapped_finish != NULL) {
        wire_set_text(writer, candidate, "finishReason", mapped_finish);
    }
    wire_set_count(writer, candidate, "index", 0);
    cJSON *candidates = wire_new_array(writer);
    wire_append(writer, candidates, candidate);
    cJSON *chunk = wire_new_object(writer);
    if (feed->state.id != NULL) {
        wire_set_text(writer, chunk, "responseId", feed->state.id);
    }
    wire_set(writer, chunk, "candidates", candidates);
    if (feed->state.model != NULL) {
        wire_set_text(writer, chunk, "modelVersion", feed->state.model);
    }
    return chunk;
}

/** A chunk holding one part, which it consumes. */
static spisor_status append_part(gemini_encode_feed *feed, wire_writer *writer, cJSON *part) {
    cJSON *parts = wire_new_array(writer);
    wire_append(writer, parts, part);
    return append_frame(feed, writer, chunk_of(writer, feed, parts, NULL, NULL));
}

static spisor_status encode_text(gemini_encode_feed *feed, wire_writer *writer, const forebay_ir_event *event) {
    cJSON *part = wire_new_object(writer);
    if (event->kind != FOREBAY_IR_EVENT_TEXT_DELTA) {
        wire_set_flag(writer, part, "thought", 1);
    }
    if (event->kind == FOREBAY_IR_EVENT_THINKING_SIGNATURE) {
        wire_set_text(writer, part, "text", "");
        wire_set_text_or_null(writer, part, "thoughtSignature", event->signature);
    } else {
        wire_set_text_or_null(writer, part, "text", event->text);
    }
    gemini_set_part_extra(writer, part, event->extensions);
    return append_part(feed, writer, part);
}

/** Opens the tool use a block start begins: its id unless read from its name, its name and its other members. */
static spisor_status open_tool(gemini_encode_feed *feed, const forebay_ir_event *event) {
    gemini_encode_state *state = &feed->state;
    int from_name = wire_extension_flag_is_set(event->extensions, GEMINI_EXTENSION_ID_FROM_NAME);
    state->tool_input.length = 0;
    state->tool_open = 1;
    state->tool_args_absent = (uint32_t)wire_extension_flag_is_set(event->extensions, GEMINI_EXTENSION_ARGS_IS_ABSENT);
    int opened = replace_text(&state->tool_id, from_name ? NULL : event->tool_use_id) &&
                 replace_text(&state->tool_name, event->tool_name) &&
                 replace_with_json(&state->tool_part_extra,
                                   wire_extension_of(event->extensions, GEMINI_EXTENSION_PART_EXTRA_RAW)) &&
                 replace_with_json(&state->tool_inner_extra,
                                   wire_extension_of(event->extensions, GEMINI_EXTENSION_INNER_EXTRA_RAW));
    return opened ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** Sets the members of a kept JSON record over `object`. */
static void set_kept(wire_writer *writer, cJSON *object, const char *kept) {
    if (kept == NULL || object == NULL || writer->status != SPISOR_OK) {
        return;
    }
    int out_of_memory = 0;
    cJSON *record = spisor_parse_json_reporting((const uint8_t *)kept, strlen(kept), &out_of_memory);
    if (record == NULL) {
        writer->status = SPISOR_OUT_OF_MEMORY;
        return;
    }
    cJSON *member = record->child;
    while (member != NULL && writer->status == SPISOR_OK) {
        cJSON *next = member->next;
        cJSON *detached = cJSON_DetachItemViaPointer(record, member);
        wire_set(writer, object, detached->string, detached);
        member = next;
    }
    cJSON_Delete(record);
}

/**
 * The arguments the tool's input deltas joined: the empty object for empty text, as OpenAI's empty arguments are;
 * NULL, `*unreadable` 1, for text that is no JSON.
 */
static cJSON *joined_args(const gemini_encode_state *state, int *unreadable) {
    *unreadable = 0;
    if (state->tool_input.length == 0) {
        return cJSON_CreateObject();
    }
    int out_of_memory = 0;
    cJSON *args = spisor_parse_json_reporting(state->tool_input.bytes, state->tool_input.length, &out_of_memory);
    *unreadable = args == NULL && !out_of_memory;
    return args;
}

/** The tool use's function call part, written when its block stops. */
static spisor_status close_tool(gemini_encode_feed *feed, wire_writer *writer, ir_problem *problem) {
    gemini_encode_state *state = &feed->state;
    state->tool_open = 0;
    int unreadable = 0;
    cJSON *args = joined_args(state, &unreadable);
    if (unreadable) {
        problem->member = "the tool input deltas of a tool use";
        problem->rule = "JSON once joined";
        return SPISOR_MALFORMED;
    }
    cJSON *call = wire_new_object(writer);
    if (state->tool_id != NULL) {
        wire_set_text(writer, call, "id", state->tool_id);
    }
    wire_set_text_or_null(writer, call, "name", state->tool_name);
    if (state->tool_args_absent && state->tool_input.length == 0) {
        cJSON_Delete(args);
    } else {
        wire_set(writer, call, "args", args);
    }
    set_kept(writer, call, state->tool_inner_extra);
    cJSON *part = wire_new_object(writer);
    wire_set(writer, part, "functionCall", call);
    set_kept(writer, part, state->tool_part_extra);
    return append_part(feed, writer, part);
}

static spisor_status encode_block_start(gemini_encode_feed *feed, wire_writer *writer,
                                        const forebay_ir_event *event) {
    if (event->block_kind == FOREBAY_IR_BLOCK_TOOL_USE) {
        return open_tool(feed, event);
    }
    if (event->block != NULL) {
        return append_part(feed, writer, gemini_encode_part(writer, event->block, NULL));
    }
    return SPISOR_OK;
}

static spisor_status encode_message_delta(gemini_encode_feed *feed, wire_writer *writer,
                                          const forebay_ir_event *event) {
    const spisor_value *recorded = wire_extension_of(event->extensions, GEMINI_EXTENSION_FINISH_REASON_RAW);
    const char *mapped = gemini_stop_reason_to_wire(event->stop_reason);
    cJSON *chunk = chunk_of(writer, feed, wire_new_array(writer),
                            wire_value_of_kind(recorded, SPISOR_VALUE_TEXT), mapped);
    if (event->usage != NULL) {
        cJSON *usage = gemini_encode_usage(writer, event->usage);
        cJSON *model = chunk == NULL ? NULL : cJSON_DetachItemFromObjectCaseSensitive(chunk, "modelVersion");
        wire_set(writer, chunk, "usageMetadata", usage);
        if (model != NULL) {
            wire_set(writer, chunk, "modelVersion", model);
        }
    }
    return append_frame(feed, writer, chunk);
}

static spisor_status encode_error(gemini_encode_feed *feed, wire_writer *writer, const forebay_ir_event *event) {
    cJSON *error = wire_new_object(writer);
    wire_set_text_or_null(writer, error, "message", event->message);
    wire_set_text_or_null(writer, error, "status", event->error_type);
    wire_set_extensions(writer, error, event->extensions, GEMINI_EXTENSION_EXTRA);
    cJSON *data = wire_new_object(writer);
    wire_set(writer, data, "error", error);
    return append_frame(feed, writer, data);
}

spisor_status gemini_encode_event(gemini_encode_feed *feed, const forebay_ir_event *event, ir_problem *problem) {
    wire_writer writer = {SPISOR_OK, NULL};
    spisor_status status = SPISOR_OK;
    switch (event->kind) {
    case FOREBAY_IR_EVENT_MESSAGE_START:
        status = replace_text(&feed->state.id, event->id) && replace_text(&feed->state.model, event->model)
                     ? SPISOR_OK
                     : SPISOR_OUT_OF_MEMORY;
        break;
    case FOREBAY_IR_EVENT_CONTENT_BLOCK_START:
        status = encode_block_start(feed, &writer, event);
        break;
    case FOREBAY_IR_EVENT_TEXT_DELTA:
    case FOREBAY_IR_EVENT_THINKING_DELTA:
    case FOREBAY_IR_EVENT_THINKING_SIGNATURE:
        status = encode_text(feed, &writer, event);
        break;
    case FOREBAY_IR_EVENT_TOOL_INPUT_DELTA:
        status = event->partial_json == NULL ||
                         byte_buffer_append(&feed->state.tool_input, event->partial_json, strlen(event->partial_json))
                     ? SPISOR_OK
                     : SPISOR_OUT_OF_MEMORY;
        break;
    case FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP:
        status = feed->state.tool_open ? close_tool(feed, &writer, problem) : SPISOR_OK;
        break;
    case FOREBAY_IR_EVENT_MESSAGE_DELTA:
        status = encode_message_delta(feed, &writer, event);
        break;
    case FOREBAY_IR_EVENT_ERROR:
        status = encode_error(feed, &writer, event);
        break;
    default:
        break;
    }
    if (status == SPISOR_MALFORMED && writer.status == SPISOR_MALFORMED) {
        wire_writer_problem(&writer, problem);
    }
    return status;
}

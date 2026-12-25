#include <string.h>

#include "gemini_stream.h"
#include "spisor/allocation.h"
#include "naula/json.h"
#include "spisor/json_value.h"
#include "spisor/json_write.h"
#include "usage_map.h"
#include "wire_refusal.h"

static const char DATA_PREFIX[] = "data: ";
static const char FRAME_END[] = "\n\n";

/** A copy of `text` into `*copy`, NULL for NULL; 0 when memory runs out. */
static int copy_text(const char *text, char **copy) {
    *copy = text == NULL ? NULL : spisor_memory_duplicate_text(text);
    return text == NULL || *copy != NULL;
}

static void release_tool(gemini_open_tool *tool) {
    spisor_memory_release(tool->id);
    spisor_memory_release(tool->name);
    spisor_memory_release(tool->part_extra);
    spisor_memory_release(tool->inner_extra);
    spisor_memory_release(tool->input.bytes);
    memset(tool, 0, sizeof *tool);
}

static int copy_tool(const gemini_open_tool *tool, gemini_open_tool *copy) {
    memset(copy, 0, sizeof *copy);
    copy->index = tool->index;
    copy->args_absent = tool->args_absent;
    int copied = copy_text(tool->id, &copy->id) && copy_text(tool->name, &copy->name) &&
                 copy_text(tool->part_extra, &copy->part_extra) && copy_text(tool->inner_extra, &copy->inner_extra) &&
                 byte_buffer_append(&copy->input, tool->input.bytes, tool->input.length);
    if (!copied) {
        release_tool(copy);
    }
    return copied;
}

int gemini_encode_state_copy(const gemini_encode_state *state, gemini_encode_state *copy) {
    memset(copy, 0, sizeof *copy);
    copy->start_usage = state->start_usage;
    copy->has_unreadable_call = state->has_unreadable_call;
    int copied = copy_text(state->id, &copy->id) && copy_text(state->model, &copy->model);
    if (copied && state->tool_count > 0) {
        copy->tools = spisor_memory_allocate_zeroed(state->tool_count, sizeof *copy->tools);
        copied = copy->tools != NULL;
    }
    for (size_t index = 0; copied && index < state->tool_count; index++) {
        copied = copy_tool(&state->tools[index], &copy->tools[index]);
        copy->tool_count += copied ? 1u : 0u;
    }
    if (!copied) {
        gemini_encode_state_release(copy);
    }
    return copied;
}

void gemini_encode_state_release(gemini_encode_state *state) {
    spisor_memory_release(state->id);
    spisor_memory_release(state->model);
    for (size_t index = 0; index < state->tool_count; index++) {
        release_tool(&state->tools[index]);
    }
    spisor_memory_release(state->tools);
    memset(state, 0, sizeof *state);
}

/** The open tool use of a block index, NULL for none. */
static gemini_open_tool *tool_of(gemini_encode_state *state, uint64_t index) {
    for (size_t at = 0; at < state->tool_count; at++) {
        if (state->tools[at].index == index) {
            return &state->tools[at];
        }
    }
    return NULL;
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
    gemini_open_tool *grown = spisor_memory_reallocate(state->tools, (state->tool_count + 1) * sizeof *grown);
    if (grown == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    state->tools = grown;
    gemini_open_tool *tool = &grown[state->tool_count];
    memset(tool, 0, sizeof *tool);
    int from_name = wire_extension_flag_is_set(event->extensions, GEMINI_EXTENSION_ID_FROM_NAME);
    tool->index = event->index;
    tool->args_absent = (uint32_t)wire_extension_flag_is_set(event->extensions, GEMINI_EXTENSION_ARGS_IS_ABSENT);
    int opened = replace_text(&tool->id, from_name ? NULL : event->tool_use_id) &&
                 replace_text(&tool->name, event->tool_name) &&
                 replace_with_json(&tool->part_extra,
                                   wire_extension_of(event->extensions, GEMINI_EXTENSION_PART_EXTRA_RAW)) &&
                 replace_with_json(&tool->inner_extra,
                                   wire_extension_of(event->extensions, GEMINI_EXTENSION_INNER_EXTRA_RAW));
    if (!opened) {
        release_tool(tool);
        return SPISOR_OUT_OF_MEMORY;
    }
    state->tool_count++;
    return SPISOR_OK;
}

/** Sets the members of a kept JSON record over `object`. */
static void set_kept(wire_writer *writer, cJSON *object, const char *kept) {
    if (kept == NULL || object == NULL || writer->status != SPISOR_OK) {
        return;
    }
    cJSON *record = NULL;
    const char *reason = NULL;
    naula_json_parse_keeping_last_value((const uint8_t *)kept, strlen(kept), &record, &reason);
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
static cJSON *joined_args(const gemini_open_tool *tool, int *unreadable) {
    *unreadable = 0;
    if (tool->input.length == 0) {
        return cJSON_CreateObject();
    }
    cJSON *args = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value(tool->input.bytes, tool->input.length, &args,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    *unreadable = args == NULL && !out_of_memory;
    return args;
}

static cJSON *function_call_part(wire_writer *writer, const gemini_open_tool *tool, cJSON *args) {
    cJSON *call = wire_new_object(writer);
    if (tool->id != NULL) {
        wire_set_text(writer, call, "id", tool->id);
    }
    wire_set_text_or_null(writer, call, "name", tool->name);
    if (tool->args_absent && tool->input.length == 0) {
        cJSON_Delete(args);
    } else {
        wire_set(writer, call, "args", args);
    }
    set_kept(writer, call, tool->inner_extra);
    cJSON *part = wire_new_object(writer);
    wire_set(writer, part, "functionCall", call);
    set_kept(writer, part, tool->part_extra);
    return part;
}

/** The function call part of the tool use whose block stops, which closes it; none for arguments that are no JSON. */
static spisor_status close_tool(gemini_encode_feed *feed, wire_writer *writer, gemini_open_tool *tool) {
    int unreadable = 0;
    cJSON *args = joined_args(tool, &unreadable);
    gemini_encode_state *state = &feed->state;
    state->has_unreadable_call |= unreadable ? 1u : 0u;
    spisor_status status =
        unreadable ? SPISOR_OK : append_part(feed, writer, function_call_part(writer, tool, args));
    release_tool(tool);
    *tool = state->tools[--state->tool_count];
    return status;
}

static spisor_status add_tool_input(gemini_encode_feed *feed, const forebay_ir_event *event) {
    gemini_open_tool *tool = tool_of(&feed->state, event->index);
    if (tool == NULL || event->partial_json == NULL) {
        return SPISOR_OK;
    }
    return byte_buffer_append(&tool->input, event->partial_json, strlen(event->partial_json)) ? SPISOR_OK
                                                                                             : SPISOR_OUT_OF_MEMORY;
}

static spisor_status encode_block_stop(gemini_encode_feed *feed, wire_writer *writer, const forebay_ir_event *event) {
    gemini_open_tool *tool = tool_of(&feed->state, event->index);
    return tool == NULL ? SPISOR_OK : close_tool(feed, writer, tool);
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

/** Whether an answer of that stop reason ended where the model meant it to. */
static int ended_well(const char *stop_reason) {
    return stop_reason == NULL || strcmp(stop_reason, "tool_use") == 0 || strcmp(stop_reason, "end_turn") == 0;
}

/** @implNote Only here is it known whether a call that is no JSON was cut off, and so rightly left out. */
static spisor_status encode_message_delta(gemini_encode_feed *feed, wire_writer *writer, const forebay_ir_event *event,
                                          ir_problem *problem) {
    if (feed->state.has_unreadable_call && ended_well(event->stop_reason)) {
        problem->member = "the tool input deltas of a tool use";
        problem->rule = "JSON once joined";
        return SPISOR_MALFORMED;
    }
    const spisor_value *recorded = wire_extension_of(event->extensions, GEMINI_EXTENSION_FINISH_REASON_RAW);
    const char *mapped = gemini_stop_reason_to_wire(event->stop_reason);
    cJSON *chunk = chunk_of(writer, feed, wire_new_array(writer),
                            wire_value_of_kind(recorded, SPISOR_VALUE_TEXT), mapped);
    forebay_ir_usage merged;
    usage_merge(&merged, &feed->state.start_usage, event->usage == NULL ? &feed->state.start_usage : event->usage);
    if (event->usage != NULL || usage_is_counted(&merged)) {
        cJSON *usage = gemini_encode_usage(writer, &merged);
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

static void keep_start_usage(gemini_encode_state *state, const forebay_ir_usage *usage) {
    if (usage != NULL) {
        usage_copy(&state->start_usage, usage);
        state->start_usage.extensions = NULL;
    }
}

spisor_status gemini_encode_event(gemini_encode_feed *feed, const forebay_ir_event *event, ir_problem *problem) {
    wire_writer writer = {SPISOR_OK, NULL};
    spisor_status status = SPISOR_OK;
    switch (event->kind) {
    case FOREBAY_IR_EVENT_MESSAGE_START:
        status = replace_text(&feed->state.id, event->id) && replace_text(&feed->state.model, event->model)
                     ? SPISOR_OK
                     : SPISOR_OUT_OF_MEMORY;
        keep_start_usage(&feed->state, event->usage);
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
        status = add_tool_input(feed, event);
        break;
    case FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP:
        status = encode_block_stop(feed, &writer, event);
        break;
    case FOREBAY_IR_EVENT_MESSAGE_DELTA:
        status = encode_message_delta(feed, &writer, event, problem);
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

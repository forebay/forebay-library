#include <string.h>

#include "anthropic_encode.h"
#include "ir_request.h"

/**
 * The maximum of a request that names none, since Anthropic requires one: no more than any model Anthropic still serves
 * itself may be asked for, 64000 being the least of them.
 */
#define DEFAULT_MAX_TOKENS 32000u
/** The room past a thinking budget such a request is left, since the maximum must be above the budget. */
#define ROOM_PAST_BUDGET 4096u

static int has_noted_thinking(const forebay_ir_message *message) {
    for (size_t index = 0; index < message->content_count; index++) {
        if (ir_is_noted_thinking(&message->content[index])) {
            return 1;
        }
    }
    return 0;
}

/** A message's blocks without another service's notes, whose signatures Anthropic would refuse. */
static cJSON *sent_blocks(wire_writer *writer, const forebay_ir_message *message) {
    if (!has_noted_thinking(message)) {
        return anthropic_encode_block_list(writer, message->content, message->content_count);
    }
    cJSON *list = wire_new_array(writer);
    for (size_t index = 0; index < message->content_count; index++) {
        if (!ir_is_noted_thinking(&message->content[index])) {
            cJSON *one = anthropic_encode_block_list(writer, &message->content[index], 1);
            wire_append(writer, list, one == NULL ? NULL : cJSON_DetachItemFromArray(one, 0));
            cJSON_Delete(one);
        }
    }
    return list;
}

static cJSON *encode_message(wire_writer *writer, const forebay_ir_message *message) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", message->role);
    if (has_noted_thinking(message)) {
        wire_set(writer, wire, "content", sent_blocks(writer, message));
    } else {
        anthropic_set_content(writer, wire, "content", message->extensions, ANTHROPIC_EXTENSION_CONTENT_IS_STRING,
                              message->content, message->content_count);
    }
    wire_set_extensions(writer, wire, message->extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire;
}

static int has_role(const forebay_ir_message *message, const char *role) {
    return strcmp(message->role, role) == 0;
}

/** Whether a message's role is one Anthropic does not take, such as OpenAI's `tool`, so it joins a user turn. */
static int is_folded(const forebay_ir_message *message) {
    return !has_role(message, "user") && !has_role(message, "assistant");
}

/** Appends a message's blocks to a user turn's content, a string content first turned into its one text block. */
static void append_blocks(wire_writer *writer, cJSON *turn, const forebay_ir_message *message) {
    if (writer->status != SPISOR_OK) {
        return;
    }
    cJSON *content = cJSON_GetObjectItemCaseSensitive(turn, "content");
    if (cJSON_IsString(content)) {
        cJSON *text = wire_new_object(writer);
        wire_set_text(writer, text, "type", "text");
        wire_set_text(writer, text, "text", content->valuestring);
        cJSON *list = wire_new_array(writer);
        wire_append(writer, list, text);
        wire_set(writer, turn, "content", list);
        content = cJSON_GetObjectItemCaseSensitive(turn, "content");
    }
    cJSON *blocks = sent_blocks(writer, message);
    while (writer->status == SPISOR_OK && cJSON_IsArray(content) && blocks != NULL && blocks->child != NULL) {
        wire_append(writer, content, cJSON_DetachItemViaPointer(blocks, blocks->child));
    }
    cJSON_Delete(blocks);
}

/** A user turn holding a folded message's blocks, which a user message after it may join. */
static cJSON *folded_turn(wire_writer *writer, const forebay_ir_message *message) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", "user");
    wire_set(writer, wire, "content", sent_blocks(writer, message));
    return wire;
}

/**
 * The messages, each message of a role Anthropic does not take joining the user turn before it, else opening a user
 * turn that the user message right after it joins, so the tool results OpenAI sends as `tool` messages lead the turn.
 */
static cJSON *encode_messages(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *list = wire_new_array(writer);
    cJSON *user_turn = NULL;
    int turn_is_folded = 0;
    for (size_t index = 0; index < request->message_count; index++) {
        const forebay_ir_message *message = &request->messages[index];
        if (ir_is_unsendable(message)) {
            continue;
        }
        if (is_folded(message) && user_turn != NULL) {
            append_blocks(writer, user_turn, message);
        } else if (is_folded(message)) {
            user_turn = folded_turn(writer, message);
            turn_is_folded = 1;
            wire_append(writer, list, user_turn);
            user_turn = writer->status == SPISOR_OK ? user_turn : NULL;
        } else if (has_role(message, "user") && turn_is_folded && user_turn != NULL) {
            append_blocks(writer, user_turn, message);
            wire_set_extensions(writer, user_turn, message->extensions, ANTHROPIC_EXTENSION_EXTRA);
            turn_is_folded = 0;
        } else {
            cJSON *wire = encode_message(writer, message);
            wire_append(writer, list, wire);
            user_turn = has_role(message, "user") && writer->status == SPISOR_OK ? wire : NULL;
            turn_is_folded = 0;
        }
    }
    return list;
}

static cJSON *encode_tool(wire_writer *writer, const forebay_ir_tool *tool) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "name", tool->name);
    if (tool->description != NULL) {
        wire_set_text(writer, wire, "description", tool->description);
    }
    wire_set_value(writer, wire, "input_schema", tool->input_schema, "a tool's input_schema");
    wire_set_extensions(writer, wire, tool->extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire;
}

static cJSON *encode_tools(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *list = wire_new_array(writer);
    for (size_t index = 0; index < request->tool_count; index++) {
        wire_append(writer, list, encode_tool(writer, &request->tools[index]));
    }
    return list;
}

static cJSON *encode_tool_choice(wire_writer *writer, const forebay_ir_tool_choice *choice) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "type", choice->type);
    if (choice->name != NULL) {
        wire_set_text(writer, wire, "name", choice->name);
    }
    wire_set_extensions(writer, wire, choice->extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire;
}

static void set_system(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (!request->has_system) {
        return;
    }
    anthropic_set_content(writer, wire, "system", request->extensions, ANTHROPIC_EXTENSION_SYSTEM_IS_STRING,
                          request->system, request->system_count);
}

static uint64_t default_max_tokens(const forebay_ir_thinking *thinking) {
    int has_budget = thinking != NULL && thinking->enabled && thinking->has_budget_tokens;
    return has_budget && thinking->budget_tokens > DEFAULT_MAX_TOKENS - ROOM_PAST_BUDGET
               ? thinking->budget_tokens + ROOM_PAST_BUDGET
               : DEFAULT_MAX_TOKENS;
}

/** The request's maximum, else the default, and none for an Anthropic body that had none, whose api says so itself. */
static void set_max_tokens(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (request->has_max_tokens) {
        wire_set_count(writer, wire, "max_tokens", request->max_tokens);
    } else if (!wire_extension_flag_is_set(request->extensions, ANTHROPIC_EXTENSION_MAX_TOKENS_IS_ABSENT)) {
        wire_set_count(writer, wire, "max_tokens", default_max_tokens(request->thinking));
    }
}

static void set_scalars(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    set_max_tokens(writer, wire, request);
    if (request->has_temperature) {
        wire_set_number(writer, wire, "temperature", request->temperature);
    }
    if (request->has_top_p) {
        wire_set_number(writer, wire, "top_p", request->top_p);
    }
    if (request->has_top_k) {
        wire_set_count(writer, wire, "top_k", request->top_k);
    }
    if (request->has_stop_sequences) {
        cJSON *sequences = wire_new_array(writer);
        for (size_t index = 0; index < request->stop_sequence_count; index++) {
            wire_append(writer, sequences, cJSON_CreateString(request->stop_sequences[index]));
        }
        wire_set(writer, wire, "stop_sequences", sequences);
    }
}

/** The type of thinking a request reads as: off is `disabled`, on with a budget `enabled`, and on without `adaptive`. */
static const char *derived_thinking_type(const forebay_ir_thinking *thinking) {
    if (!thinking->enabled) {
        return "disabled";
    }
    return thinking->has_budget_tokens ? "enabled" : "adaptive";
}

/**
 * The `type` recorded when the request was read and its budget as read, else the type derived_thinking_type gives and
 * the budget only of `enabled`, the one type that takes one.
 */
static void set_thinking(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (request->thinking == NULL) {
        return;
    }
    const spisor_value *recorded = wire_value_of_kind(
        wire_extension_of(request->extensions, ANTHROPIC_EXTENSION_THINKING_TYPE), SPISOR_VALUE_TEXT);
    const char *type = recorded != NULL ? recorded->text : derived_thinking_type(request->thinking);
    cJSON *thinking = wire_new_object(writer);
    wire_set_text(writer, thinking, "type", type);
    if (request->thinking->has_budget_tokens && (recorded != NULL || strcmp(type, "enabled") == 0)) {
        wire_set_count(writer, thinking, "budget_tokens", request->thinking->budget_tokens);
    }
    wire_set_record(writer, thinking, wire_extension_of(request->extensions, ANTHROPIC_EXTENSION_THINKING_EXTRA),
                    ANTHROPIC_EXTENSION_THINKING_EXTRA);
    wire_set(writer, wire, "thinking", thinking);
}

/** `output_config`: the effort, the answer's schema and what the body's had besides; none for a request of none. */
static void set_output_config(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    cJSON *config = wire_new_object(writer);
    if (ir_effort_of(request) != NULL) {
        wire_set_text(writer, config, "effort", ir_effort_of(request));
    }
    if (ir_output_schema_of(request) != NULL) {
        cJSON *format = wire_new_object(writer);
        wire_set_text(writer, format, "type", "json_schema");
        wire_set_value(writer, format, "schema", ir_output_schema_of(request), "output_schema");
        wire_set(writer, config, "format", format);
    }
    wire_set_record(writer, config, wire_extension_of(request->extensions, ANTHROPIC_EXTENSION_OUTPUT_CONFIG_EXTRA),
                    ANTHROPIC_EXTENSION_OUTPUT_CONFIG_EXTRA);
    if (cJSON_GetArraySize(config) > 0) {
        wire_set(writer, wire, "output_config", config);
    } else {
        cJSON_Delete(config);
    }
}

cJSON *anthropic_encode_request_object(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "model", request->model);
    set_system(writer, wire, request);
    wire_set(writer, wire, "messages", encode_messages(writer, request));
    if (request->has_tools) {
        wire_set(writer, wire, "tools", encode_tools(writer, request));
    }
    if (request->tool_choice != NULL) {
        wire_set(writer, wire, "tool_choice", encode_tool_choice(writer, request->tool_choice));
    }
    set_scalars(writer, wire, request);
    wire_set_flag(writer, wire, "stream", request->stream);
    set_thinking(writer, wire, request);
    set_output_config(writer, wire, request);
    if (request->metadata != NULL && request->metadata->kind != SPISOR_VALUE_NULL) {
        wire_set_value(writer, wire, "metadata", request->metadata, "metadata");
    }
    wire_set_extensions(writer, wire, request->extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire;
}

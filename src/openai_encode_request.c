#include <string.h>

#include "openai_codec.h"

static int is_role(const forebay_ir_message *message, const char *role) {
    return strcmp(message->role, role) == 0;
}

static cJSON *encode_system(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", "system");
    openai_set_content(writer, wire, request->system, request->system_count,
                       wire_extension_flag_is_set(request->extensions, OPENAI_EXTENSION_SYSTEM_IS_STRING),
                       OPENAI_EMPTY_AS_PARTS);
    return wire;
}

static const forebay_ir_block *first_tool_result(const forebay_ir_message *message) {
    for (size_t index = 0; index < message->content_count; index++) {
        if (message->content[index].kind == FOREBAY_IR_BLOCK_TOOL_RESULT) {
            return &message->content[index];
        }
    }
    return NULL;
}

static void set_tool_result(wire_writer *writer, cJSON *wire, const forebay_ir_message *message) {
    const forebay_ir_block *result = first_tool_result(message);
    if (result == NULL) {
        wire_set(writer, wire, "tool_call_id", cJSON_CreateNull());
        wire_set(writer, wire, "content", wire_new_array(writer));
        return;
    }
    wire_set_text(writer, wire, "tool_call_id", result->tool_use_id);
    openai_set_content(writer, wire, result->content, result->content_count,
                       wire_extension_flag_is_set(result->extensions, OPENAI_EXTENSION_CONTENT_IS_STRING),
                       openai_empty_content_of(result->extensions, OPENAI_EMPTY_AS_PARTS));
}

static cJSON *encode_message(wire_writer *writer, const forebay_ir_message *message) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", message->role);
    if (is_role(message, "tool")) {
        set_tool_result(writer, wire, message);
    } else {
        openai_set_assistant_members(
            writer, wire, message->content, message->content_count,
            wire_extension_flag_is_set(message->extensions, OPENAI_EXTENSION_CONTENT_IS_STRING),
            openai_empty_content_of(message->extensions, OPENAI_EMPTY_AS_PARTS));
    }
    wire_set_extensions(writer, wire, message->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

static cJSON *encode_messages(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *messages = wire_new_array(writer);
    if (request->has_system && request->system_count > 0) {
        wire_append(writer, messages, encode_system(writer, request));
    }
    for (size_t index = 0; index < request->message_count; index++) {
        wire_append(writer, messages, encode_message(writer, &request->messages[index]));
    }
    return messages;
}

/** The function of a tool: its name, description and parameters, then the members its function had besides. */
static cJSON *encode_function(wire_writer *writer, const forebay_ir_tool *tool) {
    cJSON *function = wire_new_object(writer);
    wire_set_text(writer, function, "name", tool->name);
    if (tool->description != NULL) {
        wire_set_text(writer, function, "description", tool->description);
    }
    wire_set_value(writer, function, "parameters", tool->input_schema, "a tool's input_schema");
    wire_set_record(writer, function, wire_extension_of(tool->extensions, OPENAI_EXTENSION_FUNCTION_EXTRA_RAW),
                    "a tool's $functionExtraRaw");
    return function;
}

/** A tool, a function unless its extensions name another `type`, which they then hold whole. */
static cJSON *encode_tool(wire_writer *writer, const forebay_ir_tool *tool) {
    cJSON *wire = wire_new_object(writer);
    if (wire_extension_of(wire_extension_of(tool->extensions, OPENAI_EXTENSION_EXTRA), "type") == NULL) {
        wire_set_text(writer, wire, "type", "function");
        wire_set(writer, wire, "function", encode_function(writer, tool));
    }
    wire_set_extensions(writer, wire, tool->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

static cJSON *encode_tools(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *tools = wire_new_array(writer);
    for (size_t index = 0; index < request->tool_count; index++) {
        wire_append(writer, tools, encode_tool(writer, &request->tools[index]));
    }
    return tools;
}

static cJSON *encode_tool_choice(wire_writer *writer, const forebay_ir_tool_choice *choice) {
    if (strcmp(choice->type, "tool") != 0) {
        const char *type = strcmp(choice->type, "any") == 0 ? "required" : choice->type;
        return writer->status == SPISOR_OK ? cJSON_CreateString(type) : NULL;
    }
    cJSON *function = wire_new_object(writer);
    wire_set_text_or_null(writer, function, "name", choice->name);
    wire_set_record(writer, function, wire_extension_of(choice->extensions, OPENAI_EXTENSION_FUNCTION_EXTRA_RAW),
                    "tool_choice's $functionExtraRaw");
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "type", "function");
    wire_set(writer, wire, "function", function);
    wire_set_extensions(writer, wire, choice->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

static void set_stop(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (!request->has_stop_sequences) {
        return;
    }
    if (request->stop_sequence_count == 1 &&
        wire_extension_flag_is_set(request->extensions, OPENAI_EXTENSION_STOP_IS_STRING)) {
        wire_set_text(writer, wire, "stop", request->stop_sequences[0]);
        return;
    }
    cJSON *stop = wire_new_array(writer);
    for (size_t index = 0; index < request->stop_sequence_count; index++) {
        wire_append(writer, stop, writer->status == SPISOR_OK ? cJSON_CreateString(request->stop_sequences[index])
                                                              : NULL);
    }
    wire_set(writer, wire, "stop", stop);
}

cJSON *openai_encode_request_object(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "model", request->model);
    wire_set(writer, wire, "messages", encode_messages(writer, request));
    if (request->has_tools) {
        wire_set(writer, wire, "tools", encode_tools(writer, request));
    }
    if (request->tool_choice != NULL) {
        wire_set(writer, wire, "tool_choice", encode_tool_choice(writer, request->tool_choice));
    }
    if (request->has_max_tokens) {
        wire_set_count(writer, wire, "max_tokens", request->max_tokens);
    }
    if (request->has_temperature) {
        wire_set_number(writer, wire, "temperature", request->temperature);
    }
    if (request->has_top_p) {
        wire_set_number(writer, wire, "top_p", request->top_p);
    }
    set_stop(writer, wire, request);
    wire_set_flag(writer, wire, "stream", request->stream);
    wire_set_extensions(writer, wire, request->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

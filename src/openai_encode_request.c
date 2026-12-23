#include <string.h>

#include "ir_request.h"
#include "openai_codec.h"

static int is_role(const forebay_ir_message *message, const char *role) {
    return strcmp(message->role, role) == 0;
}

static openai_string_rule string_rule_of(const spisor_value *extensions, const char *flag) {
    return wire_extension_flag_is_set(extensions, flag) ? OPENAI_STRING_ONE_PLAIN : OPENAI_STRING_NEVER;
}

/** The leading system message a request without a fitting $systemLayout gets, holding every system block. */
static cJSON *encode_system(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", "system");
    openai_set_content(writer, wire, request->system, request->system_count,
                       string_rule_of(request->extensions, OPENAI_EXTENSION_SYSTEM_IS_STRING), OPENAI_EMPTY_AS_PARTS);
    return wire;
}

/** One system message of a $systemLayout item, holding `count` system blocks from `first` on. */
static cJSON *encode_laid_out_system(wire_writer *writer, const spisor_value *item, const forebay_ir_block *first,
                                     size_t count) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", "system");
    openai_empty_content empty = wire_extension_flag_is_set(item, "isAbsent") ? OPENAI_EMPTY_LEFT_OUT
                                 : wire_extension_flag_is_set(item, "isNull") ? OPENAI_EMPTY_AS_NULL
                                                                              : OPENAI_EMPTY_AS_PARTS;
    openai_set_content(writer, wire, first, count, string_rule_of(item, "isString"), empty);
    wire_set_record(writer, wire, wire_extension_of(item, "extra"), OPENAI_EXTENSION_SYSTEM_LAYOUT);
    return wire;
}

static int layout_item_counts(const spisor_value *item, uint64_t *position, uint64_t *blocks) {
    return wire_value_of_kind(item, SPISOR_VALUE_RECORD) != NULL &&
           wire_value_count(wire_extension_of(item, "position"), position) &&
           wire_value_count(wire_extension_of(item, "blocks"), blocks);
}

/** Whether a $systemLayout places exactly the request's system blocks, in positions that never go back. */
static int layout_fits(const spisor_value *layout, size_t system_count) {
    if (layout == NULL || layout->count == 0) {
        return 0;
    }
    uint64_t placed = 0;
    uint64_t last_position = 0;
    for (size_t index = 0; index < layout->count; index++) {
        uint64_t position = 0;
        uint64_t blocks = 0;
        if (!layout_item_counts(&layout->items[index], &position, &blocks) || position < last_position ||
            blocks > system_count - placed) {
            return 0;
        }
        placed += blocks;
        last_position = position;
    }
    return placed == system_count;
}

/** The system messages of a layout, in its order, each written once the messages before its position are. */
typedef struct system_cursor {
    const spisor_value *layout;
    const forebay_ir_block *blocks;
    size_t next_item;
    size_t next_block;
} system_cursor;

static void append_systems_up_to(wire_writer *writer, cJSON *messages, system_cursor *cursor, int all) {
    while (cursor->layout != NULL && cursor->next_item < cursor->layout->count) {
        const spisor_value *item = &cursor->layout->items[cursor->next_item];
        uint64_t position = 0;
        uint64_t blocks = 0;
        layout_item_counts(item, &position, &blocks);
        if (!all && position > (uint64_t)cJSON_GetArraySize(messages)) {
            return;
        }
        const forebay_ir_block *first = blocks == 0 ? NULL : cursor->blocks + cursor->next_block;
        wire_append(writer, messages, encode_laid_out_system(writer, item, first, (size_t)blocks));
        cursor->next_block += (size_t)blocks;
        cursor->next_item++;
    }
}

static void set_tool_result(wire_writer *writer, cJSON *wire, const forebay_ir_block *result) {
    wire_set_text(writer, wire, "tool_call_id", result->tool_use_id);
    openai_set_content(writer, wire, result->content, result->content_count,
                       string_rule_of(result->extensions, OPENAI_EXTENSION_CONTENT_IS_STRING),
                       openai_empty_content_of(result->extensions, OPENAI_EMPTY_AS_PARTS));
}

static const forebay_ir_block *first_tool_result(const forebay_ir_message *message) {
    for (size_t index = 0; index < message->content_count; index++) {
        if (message->content[index].kind == FOREBAY_IR_BLOCK_TOOL_RESULT) {
            return &message->content[index];
        }
    }
    return NULL;
}

/** A `tool` message as this service read it: its one tool result, or a null id and no content for none. */
static cJSON *encode_tool_message(wire_writer *writer, const forebay_ir_message *message) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", message->role);
    const forebay_ir_block *result = first_tool_result(message);
    if (result == NULL) {
        wire_set(writer, wire, "tool_call_id", writer->status == SPISOR_OK ? cJSON_CreateNull() : NULL);
        wire_set(writer, wire, "content", wire_new_array(writer));
    } else {
        set_tool_result(writer, wire, result);
    }
    wire_set_extensions(writer, wire, message->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

/** A `tool` message of one tool result block another message held. */
static cJSON *encode_split_result(wire_writer *writer, const forebay_ir_block *result) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", "tool");
    set_tool_result(writer, wire, result);
    return wire;
}

/** A message of `count` blocks from `first` on, none of them a tool result. */
static cJSON *encode_plain_message(wire_writer *writer, const forebay_ir_message *message,
                                   const forebay_ir_block *first, size_t count) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "role", message->role);
    openai_empty_content otherwise = is_role(message, "assistant") ? OPENAI_EMPTY_AS_NULL : OPENAI_EMPTY_AS_PARTS;
    openai_set_assistant_members(writer, wire, first, count,
                                 string_rule_of(message->extensions, OPENAI_EXTENSION_CONTENT_IS_STRING),
                                 openai_empty_content_of(message->extensions, otherwise));
    wire_set_extensions(writer, wire, message->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

/**
 * A message holding tool results, which OpenAI carries only as `tool` messages: each result one, in order, and each run
 * of other blocks between them a message of its own.
 */
static void append_split_message(wire_writer *writer, cJSON *messages, const forebay_ir_message *message) {
    size_t run_start = 0;
    for (size_t index = 0; index <= message->content_count; index++) {
        int at_end = index == message->content_count;
        if (!at_end && message->content[index].kind != FOREBAY_IR_BLOCK_TOOL_RESULT) {
            continue;
        }
        if (index > run_start) {
            wire_append(writer, messages,
                        encode_plain_message(writer, message, message->content + run_start, index - run_start));
        }
        if (!at_end) {
            wire_append(writer, messages, encode_split_result(writer, &message->content[index]));
        }
        run_start = index + 1;
    }
}

static void append_message(wire_writer *writer, cJSON *messages, const forebay_ir_message *message) {
    if (ir_is_empty_system_turn(message)) {
        return;
    }
    if (is_role(message, "tool")) {
        wire_append(writer, messages, encode_tool_message(writer, message));
    } else if (first_tool_result(message) != NULL) {
        append_split_message(writer, messages, message);
    } else {
        wire_append(writer, messages, encode_plain_message(writer, message, message->content, message->content_count));
    }
}

static cJSON *encode_messages(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *messages = wire_new_array(writer);
    const spisor_value *layout = wire_value_of_kind(
        wire_extension_of(request->extensions, OPENAI_EXTENSION_SYSTEM_LAYOUT), SPISOR_VALUE_LIST);
    size_t system_count = request->has_system ? request->system_count : 0;
    system_cursor cursor = {NULL, request->system, 0, 0};
    if (request->has_system && layout_fits(layout, system_count)) {
        cursor.layout = layout;
    } else if (system_count > 0) {
        wire_append(writer, messages, encode_system(writer, request));
    }
    for (size_t index = 0; index < request->message_count; index++) {
        append_systems_up_to(writer, messages, &cursor, 0);
        append_message(writer, messages, &request->messages[index]);
    }
    append_systems_up_to(writer, messages, &cursor, 1);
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

/**
 * `max_tokens` when $maxTokensField names it, else `max_completion_tokens`, which OpenAI put in its place: its reasoning
 * models reject `max_tokens`.
 */
static const char *max_tokens_key_of(const forebay_ir_request *request) {
    const spisor_value *field = wire_value_of_kind(
        wire_extension_of(request->extensions, OPENAI_EXTENSION_MAX_TOKENS_FIELD), SPISOR_VALUE_TEXT);
    return field != NULL && strcmp(field->text, "max_tokens") == 0 ? "max_tokens" : "max_completion_tokens";
}

/** Asks a stream to report its usage, which it otherwise leaves out, unless $streamOptionsIsAbsent says not to. */
static void set_stream_options(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (!request->stream ||
        wire_extension_flag_is_set(request->extensions, OPENAI_EXTENSION_STREAM_OPTIONS_IS_ABSENT)) {
        return;
    }
    cJSON *options = wire_new_object(writer);
    wire_set_flag(writer, options, "include_usage", 1);
    wire_set(writer, wire, "stream_options", options);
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
        wire_set_count(writer, wire, max_tokens_key_of(request), request->max_tokens);
    }
    if (request->has_temperature) {
        wire_set_number(writer, wire, "temperature", request->temperature);
    }
    if (request->has_top_p) {
        wire_set_number(writer, wire, "top_p", request->top_p);
    }
    if (ir_effort_of(request) != NULL) {
        wire_set_text(writer, wire, "reasoning_effort", ir_effort_of(request));
    }
    set_stop(writer, wire, request);
    if (request->stream || !wire_extension_flag_is_set(request->extensions, OPENAI_EXTENSION_STREAM_IS_ABSENT)) {
        wire_set_flag(writer, wire, "stream", request->stream);
    }
    set_stream_options(writer, wire, request);
    wire_set_extensions(writer, wire, request->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

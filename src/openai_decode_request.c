#include <string.h>

#include "openai_codec.h"
#include "spisor/allocation.h"
#include "spisor/javascript.h"
#include "wire_read.h"

/** $stopIsString, $systemIsString, $systemLayout, $maxTokensField, and $streamIsAbsent or $streamOptionsIsAbsent. */
#define REQUEST_TRANSLATOR_KEYS 5
/** $contentIsString, $contentIsNull, $contentIsAbsent or $contentIsParts. */
#define CONTENT_TRANSLATOR_KEYS 1
/** A system message's place in $systemLayout: position, blocks, isString, isNull or isAbsent, and extra. */
#define LAYOUT_ITEM_KEYS 5
/** $functionExtraRaw. */
#define FUNCTION_TRANSLATOR_KEYS 1

static const char *const REQUEST_CONSUMED[] = {"model",       "messages", "tools", "tool_choice", "max_tokens",
                                               "temperature", "top_p",    "stop",  "stream", "reasoning_effort"};
static const char *const REQUEST_CONSUMED_WITH_COMPLETION[] = {
    "model", "messages", "tools", "tool_choice", "max_completion_tokens", "temperature", "top_p", "stop", "stream",
    "reasoning_effort"};
static const char *const SYSTEM_CONSUMED[] = {"role", "content"};
static const char *const MESSAGE_CONSUMED[] = {"role", "content", "tool_calls", "reasoning_content"};
static const char *const TOOL_MESSAGE_CONSUMED[] = {"role", "content", "tool_call_id"};
static const char *const FUNCTION_CONSUMED[] = {"name", "description", "parameters"};
static const char *const FUNCTION_TOOL_CONSUMED[] = {"type", "function"};
static const char *const OTHER_TOOL_CONSUMED[] = {"function"};
static const char *const CHOICE_FUNCTION_CONSUMED[] = {"name"};

/** The flag that says how a content arrived, NULL for parts, which need none. */
static const char *shape_flag_of(openai_content_shape shape) {
    switch (shape) {
    case OPENAI_CONTENT_STRING:
        return OPENAI_EXTENSION_CONTENT_IS_STRING;
    case OPENAI_CONTENT_NULL:
        return OPENAI_EXTENSION_CONTENT_IS_NULL;
    case OPENAI_CONTENT_ABSENT:
        return OPENAI_EXTENSION_CONTENT_IS_ABSENT;
    default:
        return NULL;
    }
}

static void put_shape(wire_reader *reader, wire_extension_list *extensions, openai_content_shape shape) {
    const char *flag = shape_flag_of(shape);
    if (flag != NULL) {
        wire_extensions_put_flag(reader, extensions, flag);
    }
}

static int is_role(const cJSON *message, const char *role) {
    const char *text = wire_string(wire_member(message, "role"));
    return text != NULL && strcmp(text, role) == 0;
}

/** The one tool result block a `tool` message reads as. */
static void decode_tool_result(wire_reader *reader, const cJSON *wire, forebay_ir_message *message) {
    forebay_ir_block *result = wire_take(reader, 1, sizeof *result);
    const cJSON *content = wire_member(wire, "content");
    size_t count = openai_content_block_count(content);
    forebay_ir_block *blocks = wire_take(reader, count, sizeof *blocks);
    if (result == NULL || (count > 0 && blocks == NULL)) {
        return;
    }
    result->kind = FOREBAY_IR_BLOCK_TOOL_RESULT;
    result->tool_use_id = wire_copy_text(reader, wire_string_or_empty(wire_member(wire, "tool_call_id")));
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, CONTENT_TRANSLATOR_KEYS, 0);
    put_shape(reader, &extensions, openai_decode_content(reader, content, blocks));
    result->content = blocks;
    result->content_count = count;
    result->extensions = wire_extensions_finish(reader, &extensions);
    message->content = result;
    message->content_count = 1;
}

static void decode_message(body_reading *reading, const cJSON *wire, forebay_ir_message *message) {
    wire_reader *reader = &reading->reader;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, CONTENT_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(wire));
    message->role = wire_copy_text(reader, wire_string_or_empty(wire_member(wire, "role")));
    if (is_role(wire, "tool")) {
        decode_tool_result(reader, wire, message);
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(TOOL_MESSAGE_CONSUMED));
    } else {
        openai_content_shape shape =
            openai_decode_message_blocks(reading, wire, 0, &message->content, &message->content_count);
        if (shape == OPENAI_CONTENT_PARTS && openai_content_block_count(wire_member(wire, "content")) == 0 &&
            cJSON_IsArray(wire_member(wire, "content"))) {
            wire_extensions_put_flag(reader, &extensions, OPENAI_EXTENSION_CONTENT_IS_PARTS);
        }
        put_shape(reader, &extensions, shape);
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(MESSAGE_CONSUMED));
    }
    message->extensions = wire_extensions_finish(reader, &extensions);
}

static void put_layout_flag(wire_reader *reader, wire_extension_list *members, const char *key, int set) {
    spisor_value flag = {SPISOR_VALUE_BOOLEAN, set ? 1u : 0u, 0, NULL, 0, NULL, NULL, 0};
    wire_extensions_put_value(reader, members, key, &flag);
}

/** A system message's place in $systemLayout: its position among the messages, its blocks, its shape and extra. */
static void fill_layout_item(wire_reader *reader, const cJSON *message, size_t position, spisor_value *item) {
    const cJSON *content = wire_member(message, "content");
    spisor_value position_value = {SPISOR_VALUE_NUMBER, 0, (double)position, NULL, 0, NULL, NULL, 0};
    spisor_value blocks = {SPISOR_VALUE_NUMBER, 0, (double)openai_content_block_count(content), NULL, 0, NULL, NULL, 0};
    wire_extension_list members;
    wire_extensions_begin(reader, &members, LAYOUT_ITEM_KEYS, 0);
    wire_extensions_put_value(reader, &members, "position", &position_value);
    wire_extensions_put_value(reader, &members, "blocks", &blocks);
    put_layout_flag(reader, &members, "isString", cJSON_IsString(content));
    if (content == NULL || cJSON_IsNull(content)) {
        put_layout_flag(reader, &members, content == NULL ? "isAbsent" : "isNull", 1);
    }
    const spisor_value *extra = wire_record_of_unconsumed(reader, message, WIRE_KEYS_OF(SYSTEM_CONSUMED));
    if (extra != NULL) {
        wire_extensions_put_value(reader, &members, "extra", extra);
    }
    const spisor_value *record = wire_extensions_finish(reader, &members);
    if (record != NULL) {
        *item = *record;
    }
}

static int is_system(const cJSON *item) {
    return cJSON_IsObject(item) && is_role(item, "system");
}

/** Whether the system messages are as a default body writes them: one, first, a string or a list and nothing else. */
static int is_default_system_layout(const cJSON *messages) {
    size_t systems = 0;
    size_t position = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, messages) {
        if (!cJSON_IsObject(item)) {
            continue;
        }
        if (is_system(item)) {
            const cJSON *content = wire_member(item, "content");
            if (systems++ > 0 || position > 0 || cJSON_GetArraySize(item) > 2 ||
                !(cJSON_IsString(content) || cJSON_IsArray(content))) {
                return 0;
            }
        }
        position++;
    }
    return 1;
}

/** Where each system message sat and how it was written, kept in $systemLayout unless a default body is so. */
static void put_system_layout(wire_reader *reader, const cJSON *messages, size_t system_messages,
                              wire_extension_list *extensions) {
    if (system_messages == 0 || is_default_system_layout(messages)) {
        return;
    }
    spisor_value *items = wire_take(reader, system_messages, sizeof *items);
    if (items == NULL) {
        return;
    }
    size_t index = 0;
    size_t position = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, messages) {
        if (is_system(item)) {
            fill_layout_item(reader, item, position, &items[index++]);
        }
        position += cJSON_IsObject(item) ? 1u : 0u;
    }
    spisor_value list = {SPISOR_VALUE_LIST, 0, 0, NULL, 0, items, NULL, system_messages};
    wire_extensions_put_value(reader, extensions, OPENAI_EXTENSION_SYSTEM_LAYOUT, &list);
}

/** The blocks of every `system` message, appended in order; `has_system` is 1 when there is one. */
static void decode_system(wire_reader *reader, const cJSON *messages, forebay_ir_request *request,
                          wire_extension_list *extensions) {
    size_t count = 0;
    size_t system_messages = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, messages) {
        if (is_system(item)) {
            request->has_system = 1;
            system_messages++;
            count += openai_content_block_count(wire_member(item, "content"));
        }
    }
    forebay_ir_block *blocks = wire_take(reader, count, sizeof *blocks);
    if (count > 0 && blocks == NULL) {
        return;
    }
    size_t filled = 0;
    cJSON_ArrayForEach(item, messages) {
        if (is_system(item)) {
            const cJSON *content = wire_member(item, "content");
            size_t content_count = openai_content_block_count(content);
            if (content_count > 0 &&
                openai_decode_content(reader, content, blocks + filled) == OPENAI_CONTENT_STRING) {
                wire_extensions_put_flag(reader, extensions, OPENAI_EXTENSION_SYSTEM_IS_STRING);
            }
            filled += content_count;
        }
    }
    request->system = blocks;
    request->system_count = count;
    put_system_layout(reader, messages, system_messages, extensions);
}

static void decode_messages(body_reading *reading, const cJSON *messages, forebay_ir_request *request) {
    size_t count = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, messages) {
        count += cJSON_IsObject(item) && !is_system(item) ? 1u : 0u;
    }
    forebay_ir_message *decoded = wire_take(&reading->reader, count, sizeof *decoded);
    if (count > 0 && decoded == NULL) {
        return;
    }
    size_t index = 0;
    cJSON_ArrayForEach(item, messages) {
        if (cJSON_IsObject(item) && !is_system(item)) {
            decode_message(reading, item, &decoded[index++]);
        }
    }
    request->messages = decoded;
    request->message_count = count;
}

/** Puts the members of a `function` besides `consumed` under $functionExtraRaw, as one record, when there is any. */
static void put_function_extra(wire_reader *reader, wire_extension_list *extensions, const cJSON *function,
                               const char *const *consumed, size_t consumed_count) {
    const spisor_value *record = wire_record_of_unconsumed(reader, function, consumed, consumed_count);
    if (record != NULL) {
        wire_extensions_put_value(reader, extensions, OPENAI_EXTENSION_FUNCTION_EXTRA_RAW, record);
    }
}

static int is_function_tool(const cJSON *wire) {
    const char *type = wire_string(wire_member(wire, "type"));
    return type != NULL && strcmp(type, "function") == 0;
}

/** A tool; a `type` other than function is kept in its extensions with its other members, so writing restores it. */
static void decode_tool(wire_reader *reader, const cJSON *wire, forebay_ir_tool *tool) {
    const cJSON *function = wire_map(wire_member(wire, "function"));
    const cJSON *parameters = wire_member(function, "parameters");
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, FUNCTION_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(wire));
    tool->name = wire_copy_text(reader, wire_string_or_empty(wire_member(function, "name")));
    tool->description = wire_copy_text(reader, wire_string(wire_member(function, "description")));
    tool->input_schema = parameters == NULL || cJSON_IsNull(parameters) ? wire_null_value()
                                                                         : wire_copy_value(reader, parameters);
    put_function_extra(reader, &extensions, function, WIRE_KEYS_OF(FUNCTION_CONSUMED));
    if (is_function_tool(wire)) {
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(FUNCTION_TOOL_CONSUMED));
    } else {
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(OTHER_TOOL_CONSUMED));
    }
    tool->extensions = wire_extensions_finish(reader, &extensions);
}

static void decode_tools(wire_reader *reader, const cJSON *tools, forebay_ir_request *request) {
    size_t count = wire_map_count(tools);
    forebay_ir_tool *decoded = wire_take(reader, count, sizeof *decoded);
    if (count > 0 && decoded == NULL) {
        return;
    }
    const cJSON *item = NULL;
    for (size_t index = 0; index < count; index++) {
        item = wire_next_map(tools, item);
        decode_tool(reader, item, &decoded[index]);
    }
    request->has_tools = 1;
    request->tools = decoded;
    request->tool_count = count;
}

/** The IR type of a `tool_choice` string: `required` is `any`, any other as it is. */
static const char *choice_type_of(const char *wire_type) {
    return strcmp(wire_type, "required") == 0 ? "any" : wire_type;
}

static const forebay_ir_tool_choice *decode_tool_choice(wire_reader *reader, const cJSON *wire) {
    const cJSON *named = wire_map(wire);
    if (!cJSON_IsString(wire) && named == NULL) {
        return NULL;
    }
    forebay_ir_tool_choice *choice = wire_take(reader, 1, sizeof *choice);
    if (choice == NULL) {
        return NULL;
    }
    choice->size = sizeof *choice;
    if (cJSON_IsString(wire)) {
        choice->type = wire_copy_text(reader, choice_type_of(wire->valuestring));
        return choice;
    }
    const cJSON *function = wire_map(wire_member(named, "function"));
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, FUNCTION_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(named));
    choice->type = "tool";
    choice->name = wire_copy_text(reader, wire_string(wire_member(function, "name")));
    put_function_extra(reader, &extensions, function, WIRE_KEYS_OF(CHOICE_FUNCTION_CONSUMED));
    wire_extensions_put_unconsumed(reader, &extensions, named, WIRE_KEYS_OF(FUNCTION_TOOL_CONSUMED));
    choice->extensions = wire_extensions_finish(reader, &extensions);
    return choice;
}

static void decode_stop_list(wire_reader *reader, const cJSON *list, forebay_ir_request *request) {
    size_t count = (size_t)cJSON_GetArraySize(list);
    const char **sequences = wire_take(reader, count, sizeof *sequences);
    if (count > 0 && sequences == NULL) {
        return;
    }
    size_t index = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        char *text = spisor_javascript_string(item);
        if (text == NULL) {
            reader->out_of_memory = 1;
            return;
        }
        sequences[index++] = wire_copy_text(reader, text);
        spisor_memory_release(text);
    }
    request->has_stop_sequences = 1;
    request->stop_sequences = sequences;
    request->stop_sequence_count = count;
}

static void decode_stop(wire_reader *reader, const cJSON *stop, forebay_ir_request *request,
                        wire_extension_list *extensions) {
    if (cJSON_IsString(stop)) {
        const char **sequences = wire_take(reader, 1, sizeof *sequences);
        if (sequences != NULL) {
            sequences[0] = wire_copy_text(reader, stop->valuestring);
            request->has_stop_sequences = 1;
            request->stop_sequences = sequences;
            request->stop_sequence_count = 1;
        }
        wire_extensions_put_flag(reader, extensions, OPENAI_EXTENSION_STOP_IS_STRING);
    } else if (cJSON_IsArray(stop)) {
        decode_stop_list(reader, stop, request);
    }
}

static void decode_members(body_reading *reading, const cJSON *root, forebay_ir_request *request) {
    wire_reader *reader = &reading->reader;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, REQUEST_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    request->model = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "model")));
    int reads_completion =
        wire_member(root, "max_tokens") == NULL && wire_member(root, "max_completion_tokens") != NULL;
    request->has_max_tokens = (uint32_t)wire_integer(
        wire_member(root, reads_completion ? "max_completion_tokens" : "max_tokens"), &request->max_tokens);
    if (wire_member(root, "max_tokens") != NULL) {
        spisor_value field = {SPISOR_VALUE_TEXT, 0, 0, "max_tokens", strlen("max_tokens"), NULL, NULL, 0};
        wire_extensions_put_value(reader, &extensions, OPENAI_EXTENSION_MAX_TOKENS_FIELD, &field);
    }
    request->has_temperature = (uint32_t)wire_number(wire_member(root, "temperature"), &request->temperature);
    request->has_top_p = (uint32_t)wire_number(wire_member(root, "top_p"), &request->top_p);
    request->effort = wire_copy_text(reader, wire_string(wire_member(root, "reasoning_effort")));
    decode_stop(reader, wire_member(root, "stop"), request, &extensions);
    wire_boolean(wire_member(root, "stream"), &request->stream);
    if (wire_member(root, "stream") == NULL) {
        wire_extensions_put_flag(reader, &extensions, OPENAI_EXTENSION_STREAM_IS_ABSENT);
    } else if (request->stream && wire_member(root, "stream_options") == NULL) {
        wire_extensions_put_flag(reader, &extensions, OPENAI_EXTENSION_STREAM_OPTIONS_IS_ABSENT);
    }
    const cJSON *messages = wire_list(wire_member(root, "messages"));
    decode_system(reader, messages, request, &extensions);
    decode_messages(reading, messages, request);
    const cJSON *tools = wire_list(wire_member(root, "tools"));
    if (tools != NULL) {
        decode_tools(reader, tools, request);
    }
    request->tool_choice = decode_tool_choice(reader, wire_member(root, "tool_choice"));
    if (reads_completion) {
        wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(REQUEST_CONSUMED_WITH_COMPLETION));
    } else {
        wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(REQUEST_CONSUMED));
    }
    request->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_request *openai_decode_request(body_reading *reading, const cJSON *root) {
    forebay_ir_request *request = wire_take(&reading->reader, 1, sizeof *request);
    if (request == NULL) {
        return NULL;
    }
    request->size = (uint32_t)sizeof *request;
    request->model = "";
    if (wire_map(root) != NULL) {
        decode_members(reading, root, request);
    }
    return reading->reader.out_of_memory ? NULL : request;
}

#include <string.h>

#include "anthropic_decode.h"
#include "wire_read.h"
#include "spisor/allocation.h"
#include "spisor/javascript.h"

/** $contentIsString. */
#define MESSAGE_TRANSLATOR_KEYS 1
/** $systemIsString, $thinkingType, $thinkingExtra, $outputConfigExtra and $maxTokensIsAbsent. */
#define REQUEST_TRANSLATOR_KEYS 5

static const char *const REQUEST_CONSUMED[] = {
    "model",   "system",     "messages", "tools", "tool_choice",    "max_tokens", "temperature",
    "top_p",   "top_k",      "stop_sequences",    "stream",         "thinking",   "metadata",
    "output_config"};
static const char *const MESSAGE_CONSUMED[] = {"role", "content"};
static const char *const TOOL_CONSUMED[] = {"name", "description", "input_schema"};
static const char *const TOOL_CHOICE_CONSUMED[] = {"type", "name"};
static const char *const THINKING_CONSUMED[] = {"type", "budget_tokens"};

/** The most members of `output_config` that are read. */
#define OUTPUT_CONFIG_READ 2

static void decode_message(wire_reader *reader, const cJSON *wire, forebay_ir_message *message) {
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, MESSAGE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(wire));
    message->role = wire_copy_text(reader, wire_string_or_empty(wire_member(wire, "role")));
    anthropic_decode_content(reader, wire_member(wire, "content"), ANTHROPIC_EXTENSION_CONTENT_IS_STRING,
                             &message->content, &message->content_count, &extensions);
    wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(MESSAGE_CONSUMED));
    message->extensions = wire_extensions_finish(reader, &extensions);
}

static const forebay_ir_message *decode_messages(wire_reader *reader, const cJSON *wire, size_t *count) {
    size_t size = wire_map_count(wire_list(wire));
    forebay_ir_message *messages = wire_take(reader, size, sizeof *messages);
    const cJSON *item = NULL;
    for (size_t index = 0; messages != NULL && index < size; index++) {
        item = wire_next_map(wire, item);
        decode_message(reader, item, &messages[index]);
    }
    *count = messages == NULL ? 0 : size;
    return messages;
}

static void decode_tool(wire_reader *reader, const cJSON *wire, forebay_ir_tool *tool) {
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, 0, (size_t)cJSON_GetArraySize(wire));
    const cJSON *input_schema = wire_member(wire, "input_schema");
    tool->name = wire_copy_text(reader, wire_string_or_empty(wire_member(wire, "name")));
    tool->description = wire_copy_text(reader, wire_string(wire_member(wire, "description")));
    tool->input_schema = input_schema == NULL || cJSON_IsNull(input_schema)
                             ? wire_null_value()
                             : wire_copy_value(reader, input_schema);
    wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(TOOL_CONSUMED));
    tool->extensions = wire_extensions_finish(reader, &extensions);
}

static const forebay_ir_tool *decode_tools(wire_reader *reader, const cJSON *wire, size_t *count) {
    size_t size = wire_map_count(wire);
    forebay_ir_tool *tools = wire_take(reader, size, sizeof *tools);
    const cJSON *item = NULL;
    for (size_t index = 0; tools != NULL && index < size; index++) {
        item = wire_next_map(wire, item);
        decode_tool(reader, item, &tools[index]);
    }
    *count = tools == NULL ? 0 : size;
    return tools;
}

static const forebay_ir_tool_choice *decode_tool_choice(wire_reader *reader, const cJSON *wire) {
    forebay_ir_tool_choice *choice = wire_take(reader, 1, sizeof *choice);
    if (choice == NULL) {
        return NULL;
    }
    choice->size = sizeof *choice;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, 0, (size_t)cJSON_GetArraySize(wire));
    choice->type = wire_copy_text(reader, wire_string_or_empty(wire_member(wire, "type")));
    choice->name = wire_copy_text(reader, wire_string(wire_member(wire, "name")));
    wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(TOOL_CHOICE_CONSUMED));
    choice->extensions = wire_extensions_finish(reader, &extensions);
    return choice;
}

/** The system prompt; a string is one text block flagged `$systemIsString`, and a value that is no list is absent. */
static void decode_system(wire_reader *reader, const cJSON *system, forebay_ir_request *request,
                          wire_extension_list *extensions) {
    request->has_system = (uint32_t)anthropic_decode_content(reader, system, ANTHROPIC_EXTENSION_SYSTEM_IS_STRING,
                                                             &request->system, &request->system_count, extensions);
}

static void decode_thinking(wire_reader *reader, const cJSON *wire, forebay_ir_request *request,
                            wire_extension_list *extensions) {
    const cJSON *map = wire_map(wire);
    forebay_ir_thinking *thinking = map == NULL ? NULL : wire_take(reader, 1, sizeof *thinking);
    if (thinking == NULL) {
        return;
    }
    thinking->size = sizeof *thinking;
    const cJSON *type = wire_member(map, "type");
    const char *type_text = wire_string(type);
    thinking->enabled = type_text == NULL || strcmp(type_text, "disabled") != 0 ? 1u : 0u;
    thinking->has_budget_tokens = (uint32_t)wire_integer(wire_member(map, "budget_tokens"),
                                                         &thinking->budget_tokens);
    request->thinking = thinking;
    const char *display = wire_string(wire_member(map, "display"));
    request->shows_thinking = display != NULL && strcmp(display, "summarized") == 0 ? 1u : 0u;
    wire_extensions_put_json(reader, extensions, ANTHROPIC_EXTENSION_THINKING_TYPE,
                             type_text == NULL ? NULL : type);
    const spisor_value *extra = wire_record_of_unconsumed(reader, map, WIRE_KEYS_OF(THINKING_CONSUMED));
    if (extra != NULL) {
        wire_extensions_put_value(reader, extensions, ANTHROPIC_EXTENSION_THINKING_EXTRA, extra);
    }
}

static const char *const *decode_stop_sequences(wire_reader *reader, const cJSON *list, size_t *count) {
    size_t size = (size_t)cJSON_GetArraySize(list);
    const char **sequences = wire_take(reader, size, sizeof *sequences);
    const cJSON *item = NULL;
    size_t index = 0;
    cJSON_ArrayForEach(item, list) {
        if (sequences == NULL) {
            break;
        }
        char *text = spisor_javascript_string(item);
        if (text == NULL) {
            reader->out_of_memory = 1;
            break;
        }
        sequences[index++] = wire_copy_text(reader, text);
        spisor_memory_release(text);
    }
    *count = sequences == NULL ? 0 : size;
    return sequences;
}

static void decode_scalars(wire_reader *reader, const cJSON *root, forebay_ir_request *request) {
    request->has_max_tokens = (uint32_t)wire_integer(wire_member(root, "max_tokens"),
                                                     &request->max_tokens);
    request->has_temperature = (uint32_t)wire_number(wire_member(root, "temperature"),
                                                     &request->temperature);
    request->has_top_p = (uint32_t)wire_number(wire_member(root, "top_p"), &request->top_p);
    request->has_top_k = (uint32_t)wire_integer(wire_member(root, "top_k"), &request->top_k);
    const cJSON *stop_sequences = wire_list(wire_member(root, "stop_sequences"));
    request->has_stop_sequences = stop_sequences != NULL;
    request->stop_sequences = decode_stop_sequences(reader, stop_sequences, &request->stop_sequence_count);
    const cJSON *metadata = wire_map(wire_member(root, "metadata"));
    request->metadata = metadata == NULL ? NULL : wire_copy_value(reader, metadata);
}

/** The schema of a `format` that asks for JSON by one, NULL for any other. */
static const cJSON *schema_of(const cJSON *format) {
    const char *type = wire_string(wire_member(format, "type"));
    return type != NULL && strcmp(type, "json_schema") == 0 && cJSON_GetArraySize(format) == 2
               ? wire_map(wire_member(format, "schema"))
               : NULL;
}

/** Reads the effort and the answer's schema, every other member of `output_config` kept in $outputConfigExtra. */
static void decode_output_config(wire_reader *reader, const cJSON *config, forebay_ir_request *request,
                                 wire_extension_list *extensions) {
    const char *effort = wire_string(wire_member(config, "effort"));
    const cJSON *schema = schema_of(wire_member(config, "format"));
    const char *read[OUTPUT_CONFIG_READ];
    size_t read_count = 0;
    if (effort != NULL) {
        request->effort = wire_copy_text(reader, effort);
        read[read_count++] = "effort";
    }
    if (schema != NULL) {
        request->output_schema = wire_copy_value(reader, schema);
        read[read_count++] = "format";
    }
    const spisor_value *extra = config == NULL ? NULL : wire_record_of_unconsumed(reader, config, read, read_count);
    if (extra != NULL) {
        wire_extensions_put_value(reader, extensions, ANTHROPIC_EXTENSION_OUTPUT_CONFIG_EXTRA, extra);
    }
}

static int is_role(const cJSON *message, const char *role) {
    const char *text = wire_string(wire_member(message, "role"));
    return text != NULL && strcmp(text, role) == 0;
}

/** Whether a user turn holds more than tool results. */
static int is_new_input(const cJSON *message) {
    const cJSON *content = wire_member(message, "content");
    const cJSON *block = NULL;
    cJSON_ArrayForEach(block, wire_list(content)) {
        const char *type = wire_string(wire_member(block, "type"));
        if (type == NULL || strcmp(type, "tool_result") != 0) {
            return 1;
        }
    }
    return cJSON_IsString(content);
}

/**
 * The effort the last turn runs at, `effort` unless a system turn changed it.
 *
 * @implNote As Anthropic's per-message effort counts: a change right after a user turn with new input is that turn's,
 * any other waits for the next such turn, and a turn of tool results alone is none.
 */
static const char *effort_of_last_turn(const cJSON *messages, const char *effort) {
    const char *waiting = NULL;
    int follows_input = 0;
    const cJSON *message = NULL;
    cJSON_ArrayForEach(message, wire_list(messages)) {
        const char *changed =
            is_role(message, "system") ? wire_string(wire_member(wire_member(message, "output_config"), "effort")) : NULL;
        if (changed != NULL) {
            waiting = changed;
        } else if (!is_role(message, "system")) {
            follows_input = is_role(message, "user") && is_new_input(message);
        }
        if (follows_input && waiting != NULL) {
            effort = waiting;
            waiting = NULL;
        }
    }
    return effort;
}

static void decode_members(wire_reader *reader, const cJSON *root, forebay_ir_request *request) {
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, REQUEST_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    request->model = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "model")));
    request->messages = decode_messages(reader, wire_member(root, "messages"), &request->message_count);
    wire_boolean(wire_member(root, "stream"), &request->stream);
    decode_scalars(reader, root, request);
    if (!request->has_max_tokens) {
        wire_extensions_put_flag(reader, &extensions, ANTHROPIC_EXTENSION_MAX_TOKENS_IS_ABSENT);
    }
    decode_system(reader, wire_member(root, "system"), request, &extensions);
    const cJSON *tools = wire_list(wire_member(root, "tools"));
    request->has_tools = tools != NULL;
    request->tools = decode_tools(reader, tools, &request->tool_count);
    const cJSON *tool_choice = wire_map(wire_member(root, "tool_choice"));
    request->tool_choice = tool_choice == NULL ? NULL : decode_tool_choice(reader, tool_choice);
    decode_thinking(reader, wire_member(root, "thinking"), request, &extensions);
    decode_output_config(reader, wire_map(wire_member(root, "output_config")), request, &extensions);
    request->effort = wire_copy_text(reader, effort_of_last_turn(wire_member(root, "messages"), request->effort));
    wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(REQUEST_CONSUMED));
    request->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_request *anthropic_decode_request(wire_reader *reader, const cJSON *root) {
    forebay_ir_request *request = wire_take(reader, 1, sizeof *request);
    if (request == NULL) {
        return NULL;
    }
    request->size = (uint32_t)sizeof *request;
    decode_members(reader, root, request);
    return reader->out_of_memory ? NULL : request;
}

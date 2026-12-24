#include <string.h>

#include "ascii_case.h"
#include "gemini_codec.h"
#include "gemini_snake_case.h"
#include "spisor/allocation.h"
#include "spisor/javascript.h"
#include "wire_read.h"

/**
 * $systemInstructionExtra, $toolsExtra, $toolsLayout, $toolConfigExtra, $includeThoughts or its absence,
 * $thinkingConfigExtra, $generationConfigExtra, $emptyGenerationConfig and $snakeCase.
 */
#define REQUEST_TRANSLATOR_KEYS 9
/** $roleIsAbsent or $roleRaw, and $partsIsAbsent. */
#define MESSAGE_TRANSLATOR_KEYS 2
/** $parametersIsSchema. */
#define DECLARATION_TRANSLATOR_KEYS 1
/** $modeRaw or its absence, $allowedFunctionNames and $functionCallingConfigExtra. */
#define CHOICE_TRANSLATOR_KEYS 3

static const char *const REQUEST_READ[] = {"model", "contents", "systemInstruction", "tools", "toolConfig",
                                           "generationConfig"};
static const char *const SYSTEM_READ[] = {"parts"};
static const char *const DECLARATION_READ[] = {"name", "description", "parameters"};
static const char *const JSON_SCHEMA_DECLARATION_READ[] = {"name", "description", "parametersJsonSchema"};
static const char *const TOOL_CONFIG_READ[] = {"functionCallingConfig"};
static const char *const ANY_CONFIG_READ[] = {"mode", "allowedFunctionNames"};
static const char *const CONFIG_READ[] = {"mode"};
static const char *const GENERATION_READ[] = {"maxOutputTokens", "temperature", "topP", "topK", "stopSequences",
                                              "thinkingConfig"};
static const char *const ENTRY_READ[] = {"functionDeclarations"};

/** The members of `wire` not among `read`, as a record; NULL for none. */
static const spisor_value *unread_of(wire_reader *reader, const cJSON *wire, const char *const *read,
                                     size_t read_count) {
    return wire_record_of_unconsumed(reader, wire, read, read_count);
}

static void put_record(wire_reader *reader, wire_extension_list *extensions, const char *key,
                       const spisor_value *record) {
    if (record != NULL) {
        wire_extensions_put_value(reader, extensions, key, record);
    }
}

static void decode_role(wire_reader *reader, const cJSON *wire, forebay_ir_message *message,
                        wire_extension_list *extensions) {
    const cJSON *role = wire_member(wire, "role");
    const char *text = wire_string(role);
    int is_model = text != NULL && strcmp(text, "model") == 0;
    message->role = is_model ? "assistant" : "user";
    if (role == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_ROLE_IS_ABSENT);
    } else if (!is_model && (text == NULL || strcmp(text, "user") != 0)) {
        wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_ROLE_RAW, role);
    }
}

static void decode_message(wire_reader *reader, const cJSON *wire, gemini_id_plan *plan,
                           forebay_ir_message *message) {
    static const char *const read_with_parts[] = {"role", "parts"};
    static const char *const read_without_parts[] = {"role"};
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, MESSAGE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(wire));
    decode_role(reader, wire, message, &extensions);
    const cJSON *parts = wire_member(wire, "parts");
    int listed = gemini_decode_parts(reader, parts, plan, &message->content, &message->content_count);
    if (parts == NULL) {
        wire_extensions_put_flag(reader, &extensions, GEMINI_EXTENSION_PARTS_IS_ABSENT);
    }
    if (listed) {
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(read_with_parts));
    } else {
        wire_extensions_put_unconsumed(reader, &extensions, wire, WIRE_KEYS_OF(read_without_parts));
    }
    message->extensions = wire_extensions_finish(reader, &extensions);
}

static void decode_contents(wire_reader *reader, const cJSON *contents, forebay_ir_request *request) {
    gemini_id_plan plan;
    gemini_plan_request_ids(reader, contents, &plan);
    size_t count = wire_map_count(contents);
    forebay_ir_message *messages = wire_take(reader, count, sizeof *messages);
    if (count > 0 && messages == NULL) {
        return;
    }
    const cJSON *item = NULL;
    for (size_t index = 0; index < count; index++) {
        item = wire_next_map(contents, item);
        decode_message(reader, item, &plan, &messages[index]);
    }
    request->messages = messages;
    request->message_count = count;
}

static void decode_system(wire_reader *reader, const cJSON *system, forebay_ir_request *request,
                          wire_extension_list *extensions) {
    if (system == NULL) {
        return;
    }
    request->has_system = (uint32_t)gemini_decode_parts(reader, wire_member(system, "parts"), NULL,
                                                        &request->system, &request->system_count);
    put_record(reader, extensions, GEMINI_EXTENSION_SYSTEM_INSTRUCTION_EXTRA,
               unread_of(reader, system, WIRE_KEYS_OF(SYSTEM_READ)));
}

/** A declaration's schema: `parameters`, a Schema and noted as one, else `parametersJsonSchema`, which is JSON Schema. */
static void decode_declaration(wire_reader *reader, const cJSON *declaration, forebay_ir_tool *tool) {
    const cJSON *schema = wire_member(declaration, "parameters");
    const cJSON *parameters = schema != NULL ? schema : wire_member(declaration, "parametersJsonSchema");
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, DECLARATION_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(declaration));
    tool->name = wire_copy_text(reader, wire_string_or_empty(wire_member(declaration, "name")));
    tool->description = wire_copy_text(reader, wire_string(wire_member(declaration, "description")));
    tool->input_schema = parameters == NULL || cJSON_IsNull(parameters) ? wire_null_value()
                                                                         : wire_copy_value(reader, parameters);
    if (schema != NULL) {
        wire_extensions_put_flag(reader, &extensions, GEMINI_EXTENSION_PARAMETERS_IS_SCHEMA);
        wire_extensions_put_unconsumed(reader, &extensions, declaration, WIRE_KEYS_OF(DECLARATION_READ));
    } else {
        wire_extensions_put_unconsumed(reader, &extensions, declaration, WIRE_KEYS_OF(JSON_SCHEMA_DECLARATION_READ));
    }
    tool->extensions = wire_extensions_finish(reader, &extensions);
}

static const cJSON *declarations_of(const cJSON *entry) {
    return wire_list(wire_member(wire_map(entry), "functionDeclarations"));
}

/** Whether the entries are as a body is written by default: one entry of some declarations, first, of nothing else. */
static int is_default_layout(const cJSON *tools) {
    size_t declaring = 0;
    int other_seen = 0;
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, tools) {
        if (declarations_of(entry) == NULL) {
            other_seen = 1;
        } else if (other_seen || declaring++ > 0 || cJSON_GetArraySize(entry) > 1 ||
                   wire_map_count(declarations_of(entry)) == 0) {
            return 0;
        }
    }
    return 1;
}

/** One entry's place in $toolsLayout: how many declarations it holds and its other members, or that it is another. */
static void fill_layout_item(wire_reader *reader, const cJSON *entry, spisor_value *item) {
    const cJSON *declarations = declarations_of(entry);
    wire_extension_list members;
    wire_extensions_begin(reader, &members, 2, 0);
    if (declarations == NULL) {
        wire_extensions_put_flag(reader, &members, "other");
    } else {
        spisor_value count = {SPISOR_VALUE_NUMBER, 0, (double)wire_map_count(declarations), NULL, 0, NULL, NULL, 0};
        wire_extensions_put_value(reader, &members, "declarations", &count);
        put_record(reader, &members, "extra", unread_of(reader, entry, WIRE_KEYS_OF(ENTRY_READ)));
    }
    const spisor_value *record = wire_extensions_finish(reader, &members);
    if (record != NULL) {
        *item = *record;
    }
}

/** How the entries group the tools, kept in $toolsLayout when a default body would group them otherwise. */
static void put_tools_layout(wire_reader *reader, const cJSON *tools, wire_extension_list *extensions) {
    if (is_default_layout(tools)) {
        return;
    }
    size_t count = (size_t)cJSON_GetArraySize(tools);
    spisor_value *items = wire_take(reader, count, sizeof *items);
    if (items == NULL) {
        return;
    }
    size_t index = 0;
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, tools) {
        fill_layout_item(reader, entry, &items[index++]);
    }
    spisor_value list = {SPISOR_VALUE_LIST, 0, 0, NULL, 0, items, NULL, count};
    wire_extensions_put_value(reader, extensions, GEMINI_EXTENSION_TOOLS_LAYOUT, &list);
}

/** The function declarations of every tool entry as tools, every other entry kept whole in $toolsExtra. */
static void decode_tools(wire_reader *reader, const cJSON *tools, forebay_ir_request *request,
                         wire_extension_list *extensions) {
    size_t declared = 0;
    size_t others = 0;
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, tools) {
        const cJSON *declarations = declarations_of(entry);
        declared += wire_map_count(declarations);
        others += declarations == NULL ? 1u : 0u;
    }
    forebay_ir_tool *decoded = wire_take(reader, declared, sizeof *decoded);
    spisor_value *extra = wire_take(reader, others, sizeof *extra);
    if ((declared > 0 && decoded == NULL) || (others > 0 && extra == NULL)) {
        return;
    }
    size_t tool_index = 0;
    size_t extra_index = 0;
    cJSON_ArrayForEach(entry, tools) {
        const cJSON *declarations = declarations_of(entry);
        if (declarations == NULL) {
            wire_fill_value(reader, entry, &extra[extra_index++]);
            continue;
        }
        const cJSON *declaration = NULL;
        cJSON_ArrayForEach(declaration, declarations) {
            if (cJSON_IsObject(declaration)) {
                decode_declaration(reader, declaration, &decoded[tool_index++]);
            }
        }
    }
    request->has_tools = others == 0 || cJSON_GetArraySize(tools) > (int)others;
    request->tools = decoded;
    request->tool_count = declared;
    if (others > 0) {
        spisor_value list = {SPISOR_VALUE_LIST, 0, 0, NULL, 0, extra, NULL, others};
        wire_extensions_put_value(reader, extensions, GEMINI_EXTENSION_TOOLS_EXTRA, &list);
    }
    put_tools_layout(reader, tools, extensions);
}

/** The tool choice of `ANY`: of one allowed name the `tool` choice of it, else `any`, the names kept beside. */
static void decode_any(wire_reader *reader, const cJSON *allowed, forebay_ir_tool_choice *choice,
                       wire_extension_list *extensions) {
    if (cJSON_GetArraySize(allowed) == 1) {
        char *name = spisor_javascript_string(cJSON_GetArrayItem(allowed, 0));
        if (name == NULL) {
            reader->out_of_memory = 1;
            return;
        }
        choice->type = "tool";
        choice->name = wire_copy_text(reader, name);
        spisor_memory_release(name);
        return;
    }
    choice->type = "any";
    if (allowed != NULL) {
        wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_ALLOWED_FUNCTION_NAMES, allowed);
    }
}

static const forebay_ir_tool_choice *decode_tool_choice(wire_reader *reader, const cJSON *config) {
    forebay_ir_tool_choice *choice = wire_take(reader, 1, sizeof *choice);
    if (choice == NULL) {
        return NULL;
    }
    choice->size = sizeof *choice;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, CHOICE_TRANSLATOR_KEYS, 0);
    const cJSON *mode = wire_member(config, "mode");
    const char *text = wire_string(mode);
    int is_any = text != NULL && strcmp(text, "ANY") == 0;
    choice->type = "auto";
    if (is_any) {
        decode_any(reader, wire_list(wire_member(config, "allowedFunctionNames")), choice, &extensions);
    } else if (text != NULL && strcmp(text, "NONE") == 0) {
        choice->type = "none";
    } else if (mode == NULL) {
        wire_extensions_put_flag(reader, &extensions, GEMINI_EXTENSION_MODE_IS_ABSENT);
    } else if (text == NULL || strcmp(text, "AUTO") != 0) {
        wire_extensions_put_json(reader, &extensions, GEMINI_EXTENSION_MODE_RAW, mode);
    }
    put_record(reader, &extensions, GEMINI_EXTENSION_CALLING_CONFIG_EXTRA,
               is_any ? unread_of(reader, config, WIRE_KEYS_OF(ANY_CONFIG_READ))
                      : unread_of(reader, config, WIRE_KEYS_OF(CONFIG_READ)));
    choice->extensions = wire_extensions_finish(reader, &extensions);
    return choice;
}

static void decode_tool_config(wire_reader *reader, const cJSON *tool_config, forebay_ir_request *request,
                               wire_extension_list *extensions) {
    if (tool_config == NULL) {
        return;
    }
    const cJSON *config = wire_map(wire_member(tool_config, "functionCallingConfig"));
    request->tool_choice = config == NULL ? NULL : decode_tool_choice(reader, config);
    put_record(reader, extensions, GEMINI_EXTENSION_TOOL_CONFIG_EXTRA,
               config == NULL ? unread_of(reader, tool_config, NULL, 0)
                              : unread_of(reader, tool_config, WIRE_KEYS_OF(TOOL_CONFIG_READ)));
}

static void decode_stop_sequences(wire_reader *reader, const cJSON *list, forebay_ir_request *request) {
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

/** The effort a thinking level is, in the IR's spelling; NULL for none and for the level that names none. */
static const char *effort_of(wire_reader *reader, const char *level) {
    if (level == NULL || strcmp(level, "THINKING_LEVEL_UNSPECIFIED") == 0) {
        return NULL;
    }
    size_t length = strlen(level);
    char *effort = wire_take(reader, length + 1, 1);
    for (size_t index = 0; effort != NULL && index < length; index++) {
        effort[index] = ascii_lower(level[index]);
    }
    return effort;
}

static void decode_thinking(wire_reader *reader, const cJSON *config, forebay_ir_request *request,
                            wire_extension_list *extensions) {
    forebay_ir_thinking *thinking = wire_take(reader, 1, sizeof *thinking);
    if (thinking == NULL) {
        return;
    }
    thinking->size = sizeof *thinking;
    thinking->has_budget_tokens =
        (uint32_t)wire_integer(wire_member(config, "thinkingBudget"), &thinking->budget_tokens);
    thinking->enabled = thinking->has_budget_tokens && thinking->budget_tokens == 0 ? 0u : 1u;
    request->thinking = thinking;
    const cJSON *include = wire_member(config, "includeThoughts");
    if (include == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_INCLUDE_THOUGHTS_IS_ABSENT);
    } else if (cJSON_IsBool(include)) {
        wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_INCLUDE_THOUGHTS, include);
    }
    request->effort = effort_of(reader, wire_string(wire_member(config, "thinkingLevel")));
    const char *read[3];
    size_t read_count = 0;
    if (request->effort != NULL) {
        read[read_count++] = "thinkingLevel";
    }
    if (thinking->has_budget_tokens) {
        read[read_count++] = "thinkingBudget";
    }
    if (cJSON_IsBool(include)) {
        read[read_count++] = "includeThoughts";
    }
    put_record(reader, extensions, GEMINI_EXTENSION_THINKING_CONFIG_EXTRA, unread_of(reader, config, read, read_count));
}

static void decode_generation_config(wire_reader *reader, const cJSON *config, forebay_ir_request *request,
                                     wire_extension_list *extensions) {
    if (config == NULL) {
        return;
    }
    if (cJSON_GetArraySize(config) == 0) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_EMPTY_GENERATION_CONFIG);
    }
    request->has_max_tokens = (uint32_t)wire_integer(wire_member(config, "maxOutputTokens"), &request->max_tokens);
    request->has_temperature = (uint32_t)wire_number(wire_member(config, "temperature"), &request->temperature);
    request->has_top_p = (uint32_t)wire_number(wire_member(config, "topP"), &request->top_p);
    request->has_top_k = (uint32_t)wire_integer(wire_member(config, "topK"), &request->top_k);
    const cJSON *stop = wire_list(wire_member(config, "stopSequences"));
    if (stop != NULL) {
        decode_stop_sequences(reader, stop, request);
    }
    const cJSON *thinking = wire_map(wire_member(config, "thinkingConfig"));
    if (thinking != NULL) {
        decode_thinking(reader, thinking, request, extensions);
    }
    put_record(reader, extensions, GEMINI_EXTENSION_GENERATION_CONFIG_EXTRA,
               unread_of(reader, config, WIRE_KEYS_OF(GENERATION_READ)));
}

static void decode_members(wire_reader *reader, const cJSON *root, int snake_case, forebay_ir_request *request) {
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, REQUEST_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    if (snake_case) {
        wire_extensions_put_flag(reader, &extensions, GEMINI_EXTENSION_SNAKE_CASE);
    }
    const char *model = wire_string(wire_member(root, "model"));
    request->model = wire_copy_text(reader, model == NULL ? "" : model);
    decode_contents(reader, wire_list(wire_member(root, "contents")), request);
    decode_system(reader, wire_map(wire_member(root, "systemInstruction")), request, &extensions);
    const cJSON *tools = wire_list(wire_member(root, "tools"));
    if (tools != NULL) {
        decode_tools(reader, tools, request, &extensions);
    }
    decode_tool_config(reader, wire_map(wire_member(root, "toolConfig")), request, &extensions);
    decode_generation_config(reader, wire_map(wire_member(root, "generationConfig")), request, &extensions);
    wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(REQUEST_READ));
    request->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_request *gemini_decode_request(body_reading *reading, const cJSON *root) {
    forebay_ir_request *request = wire_take(&reading->reader, 1, sizeof *request);
    if (request == NULL) {
        return NULL;
    }
    request->size = (uint32_t)sizeof *request;
    request->model = "";
    if (wire_map(root) == NULL) {
        return request;
    }
    cJSON *camel_case = cJSON_Duplicate(root, 1);
    const wire_refusal_reason *both = NULL;
    gemini_respelling respelling =
        camel_case == NULL ? GEMINI_RESPELLING_OUT_OF_MEMORY : gemini_respell_to_camel_case(camel_case, &both);
    if (respelling == GEMINI_RESPELLING_OUT_OF_MEMORY) {
        reading->reader.out_of_memory = 1;
    } else if (respelling == GEMINI_RESPELLING_BOTH_SPELLINGS) {
        reading->refused = both;
    } else if (respelling == GEMINI_RESPELLED) {
        decode_members(&reading->reader, camel_case, 1, request);
    } else {
        decode_members(&reading->reader, root, 0, request);
    }
    cJSON_Delete(camel_case);
    return reading->reader.out_of_memory ? NULL : request;
}

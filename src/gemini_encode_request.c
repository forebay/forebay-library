#include <string.h>

#include "ascii_case.h"
#include "gemini_codec.h"
#include "gemini_snake_case.h"
#include "ir_request.h"
#include "spisor/allocation.h"

static const spisor_value *recorded(const spisor_value *extensions, const char *key) {
    return wire_extension_of(extensions, key);
}

/** The tool uses of every message, by id, which name the tool results; 0 when memory runs out. */
static int collect_tool_names(const forebay_ir_request *request, gemini_tool_names *names) {
    size_t count = 0;
    for (size_t message = 0; message < request->message_count; message++) {
        for (size_t block = 0; block < request->messages[message].content_count; block++) {
            count += request->messages[message].content[block].kind == FOREBAY_IR_BLOCK_TOOL_USE ? 1u : 0u;
        }
    }
    size_t room = count == 0 ? 1 : count;
    names->ids = spisor_memory_allocate_zeroed(room, sizeof *names->ids);
    names->names = spisor_memory_allocate_zeroed(room, sizeof *names->names);
    names->from_name = spisor_memory_allocate_zeroed(room, sizeof *names->from_name);
    if (names->ids == NULL || names->names == NULL || names->from_name == NULL) {
        return 0;
    }
    for (size_t message = 0; message < request->message_count; message++) {
        for (size_t index = 0; index < request->messages[message].content_count; index++) {
            const forebay_ir_block *block = &request->messages[message].content[index];
            if (block->kind == FOREBAY_IR_BLOCK_TOOL_USE) {
                names->ids[names->count] = block->id;
                names->names[names->count] = block->name;
                names->from_name[names->count++] =
                    (uint32_t)wire_extension_flag_is_set(block->extensions, GEMINI_EXTENSION_ID_FROM_NAME);
            }
        }
    }
    return 1;
}

static void release_tool_names(gemini_tool_names *names) {
    spisor_memory_release((void *)names->ids);
    spisor_memory_release((void *)names->names);
    spisor_memory_release(names->from_name);
}

/** A message's role: `model` for the assistant; for any other, as its body had it, else `user`. */
static void set_role(wire_writer *writer, cJSON *wire, const forebay_ir_message *message) {
    if (strcmp(message->role, "assistant") == 0) {
        wire_set_text(writer, wire, "role", "model");
    } else if (recorded(message->extensions, GEMINI_EXTENSION_ROLE_RAW) != NULL) {
        wire_set_value(writer, wire, "role", recorded(message->extensions, GEMINI_EXTENSION_ROLE_RAW),
                       GEMINI_EXTENSION_ROLE_RAW);
    } else if (!wire_extension_flag_is_set(message->extensions, GEMINI_EXTENSION_ROLE_IS_ABSENT)) {
        wire_set_text(writer, wire, "role", "user");
    }
}

static cJSON *encode_message(wire_writer *writer, const forebay_ir_message *message, const gemini_tool_names *names) {
    cJSON *wire = wire_new_object(writer);
    set_role(writer, wire, message);
    if (message->content_count > 0 ||
        !wire_extension_flag_is_set(message->extensions, GEMINI_EXTENSION_PARTS_IS_ABSENT)) {
        wire_set(writer, wire, "parts", gemini_encode_parts(writer, message->content, message->content_count, names));
    }
    wire_set_extensions(writer, wire, message->extensions, GEMINI_EXTENSION_EXTRA);
    return wire;
}

static cJSON *encode_contents(wire_writer *writer, const forebay_ir_request *request, const gemini_tool_names *names) {
    cJSON *contents = wire_new_array(writer);
    for (size_t index = 0; index < request->message_count; index++) {
        if (!ir_is_unsendable(&request->messages[index])) {
            wire_append(writer, contents, encode_message(writer, &request->messages[index], names));
        }
    }
    return contents;
}

/** `systemInstruction` when the request has a system or its body's had other members, its parts then empty. */
static void set_system(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (!request->has_system && recorded(request->extensions, GEMINI_EXTENSION_SYSTEM_INSTRUCTION_EXTRA) == NULL) {
        return;
    }
    cJSON *system = wire_new_object(writer);
    wire_set(writer, system, "parts", gemini_encode_parts(writer, request->system, request->system_count, NULL));
    wire_set_record(writer, system, recorded(request->extensions, GEMINI_EXTENSION_SYSTEM_INSTRUCTION_EXTRA),
                    GEMINI_EXTENSION_SYSTEM_INSTRUCTION_EXTRA);
    wire_set(writer, wire, "systemInstruction", system);
}

/**
 * A tool's schema where Google takes it: `parametersJsonSchema` for JSON Schema, `parameters` for the Schema a Gemini
 * body held there, which are mutually exclusive.
 *
 * @implNote A Schema has none of JSON Schema's `$schema` or `additionalProperties`, so a tool of another format sent
 * as one would be refused for them.
 */
static void set_parameters(wire_writer *writer, cJSON *declaration, const forebay_ir_tool *tool) {
    int is_schema = wire_extension_flag_is_set(tool->extensions, GEMINI_EXTENSION_PARAMETERS_IS_SCHEMA);
    if (is_schema || (tool->input_schema != NULL && tool->input_schema->kind != SPISOR_VALUE_NULL)) {
        wire_set_value(writer, declaration, is_schema ? "parameters" : "parametersJsonSchema", tool->input_schema,
                       "a tool's input_schema");
    }
}

static cJSON *encode_declaration(wire_writer *writer, const forebay_ir_tool *tool) {
    cJSON *declaration = wire_new_object(writer);
    wire_set_text(writer, declaration, "name", tool->name);
    if (tool->description != NULL) {
        wire_set_text(writer, declaration, "description", tool->description);
    }
    set_parameters(writer, declaration, tool);
    wire_set_extensions(writer, declaration, tool->extensions, GEMINI_EXTENSION_EXTRA);
    return declaration;
}

/** An entry holding `count` declarations of the request's tools from `first` on, then the members it had besides. */
static cJSON *declaring_entry(wire_writer *writer, const forebay_ir_request *request, size_t first, size_t count,
                              const spisor_value *extra) {
    cJSON *declarations = wire_new_array(writer);
    for (size_t index = 0; index < count; index++) {
        wire_append(writer, declarations, encode_declaration(writer, &request->tools[first + index]));
    }
    cJSON *entry = wire_new_object(writer);
    wire_set(writer, entry, "functionDeclarations", declarations);
    wire_set_record(writer, entry, extra, GEMINI_EXTENSION_TOOLS_LAYOUT);
    return entry;
}

/** The declarations a layout item holds, 0 for another entry; 0 is also answered for an item that cannot be read. */
static size_t declarations_in(const spisor_value *item) {
    uint64_t count = 0;
    return wire_value_count(wire_extension_of(item, "declarations"), &count) ? (size_t)count : 0;
}

static int is_readable_item(const spisor_value *item) {
    uint64_t count = 0;
    return wire_value_of_kind(item, SPISOR_VALUE_RECORD) != NULL &&
           (wire_extension_flag_is_set(item, "other") || wire_value_count(wire_extension_of(item, "declarations"),
                                                                           &count));
}

/**
 * Whether a layout places exactly the request's tools and its other entries, each item a record naming another entry
 * or a whole count of declarations, so it can be followed; one that does not is ignored and the tools merged.
 */
static int layout_fits(const spisor_value *layout, size_t declared, size_t others) {
    size_t declarations = 0;
    size_t other_entries = 0;
    for (size_t index = 0; layout != NULL && index < layout->count; index++) {
        const spisor_value *item = &layout->items[index];
        if (!is_readable_item(item)) {
            return 0;
        }
        if (wire_extension_flag_is_set(item, "other")) {
            other_entries++;
        } else if (declarations_in(item) > declared - declarations) {
            return 0;
        } else {
            declarations += declarations_in(item);
        }
    }
    return layout != NULL && declarations == declared && other_entries == others;
}

/** The entries as the body grouped them: each declaring entry its tools and members, each other entry as it was. */
static void append_laid_out(wire_writer *writer, cJSON *tools, const forebay_ir_request *request,
                            const spisor_value *layout, const spisor_value *extra) {
    size_t tool = 0;
    size_t other = 0;
    for (size_t index = 0; index < layout->count; index++) {
        const spisor_value *item = &layout->items[index];
        if (wire_extension_flag_is_set(item, "other")) {
            wire_append(writer, tools, wire_json_of(writer, &extra->items[other++], GEMINI_EXTENSION_TOOLS_EXTRA));
        } else {
            size_t count = declarations_in(item);
            wire_append(writer, tools, declaring_entry(writer, request, tool, count, wire_extension_of(item, "extra")));
            tool += count;
        }
    }
}

/**
 * `tools`: as the body grouped them when its $toolsLayout still fits the request, else the function declarations in
 * one entry, then the other entries the body had.
 */
static void set_tools(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    const spisor_value *extra =
        wire_value_of_kind(recorded(request->extensions, GEMINI_EXTENSION_TOOLS_EXTRA), SPISOR_VALUE_LIST);
    const spisor_value *layout =
        wire_value_of_kind(recorded(request->extensions, GEMINI_EXTENSION_TOOLS_LAYOUT), SPISOR_VALUE_LIST);
    size_t declared = request->has_tools ? request->tool_count : 0;
    size_t others = extra == NULL ? 0 : extra->count;
    if (!request->has_tools && others == 0) {
        return;
    }
    cJSON *tools = wire_new_array(writer);
    if (layout_fits(layout, declared, others)) {
        append_laid_out(writer, tools, request, layout, extra);
    } else {
        if (declared > 0) {
            wire_append(writer, tools, declaring_entry(writer, request, 0, declared, NULL));
        }
        for (size_t index = 0; index < others; index++) {
            wire_append(writer, tools, wire_json_of(writer, &extra->items[index], GEMINI_EXTENSION_TOOLS_EXTRA));
        }
    }
    wire_set(writer, wire, "tools", tools);
}

static void set_mode(wire_writer *writer, cJSON *config, const forebay_ir_tool_choice *choice) {
    const spisor_value *raw = recorded(choice->extensions, GEMINI_EXTENSION_MODE_RAW);
    if (raw != NULL) {
        wire_set_value(writer, config, "mode", raw, GEMINI_EXTENSION_MODE_RAW);
    } else if (wire_extension_flag_is_set(choice->extensions, GEMINI_EXTENSION_MODE_IS_ABSENT)) {
        return;
    } else if (strcmp(choice->type, "auto") == 0) {
        wire_set_text(writer, config, "mode", "AUTO");
    } else if (strcmp(choice->type, "none") == 0) {
        wire_set_text(writer, config, "mode", "NONE");
    } else if (strcmp(choice->type, "any") == 0) {
        wire_set_text(writer, config, "mode", "ANY");
        const spisor_value *allowed = recorded(choice->extensions, GEMINI_EXTENSION_ALLOWED_FUNCTION_NAMES);
        if (allowed != NULL) {
            wire_set_value(writer, config, "allowedFunctionNames", allowed, GEMINI_EXTENSION_ALLOWED_FUNCTION_NAMES);
        }
    } else if (strcmp(choice->type, "tool") == 0) {
        cJSON *names = wire_new_array(writer);
        wire_append(writer, names, writer->status == SPISOR_OK ? cJSON_CreateString(choice->name == NULL
                                                                                        ? ""
                                                                                        : choice->name)
                                                               : NULL);
        wire_set_text(writer, config, "mode", "ANY");
        wire_set(writer, config, "allowedFunctionNames", names);
    }
}

static void set_tool_config(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    const spisor_value *extra = recorded(request->extensions, GEMINI_EXTENSION_TOOL_CONFIG_EXTRA);
    if (request->tool_choice == NULL && extra == NULL) {
        return;
    }
    cJSON *tool_config = wire_new_object(writer);
    if (request->tool_choice != NULL) {
        cJSON *config = wire_new_object(writer);
        set_mode(writer, config, request->tool_choice);
        wire_set_record(writer, config,
                        recorded(request->tool_choice->extensions, GEMINI_EXTENSION_CALLING_CONFIG_EXTRA),
                        GEMINI_EXTENSION_CALLING_CONFIG_EXTRA);
        wire_set(writer, tool_config, "functionCallingConfig", config);
    }
    wire_set_record(writer, tool_config, extra, GEMINI_EXTENSION_TOOL_CONFIG_EXTRA);
    wire_set(writer, wire, "toolConfig", tool_config);
}

/** `thinkingLevel` in Gemini's spelling, or a budget of 0 for an effort of `none`, which Gemini has no level for. */
static void set_effort(wire_writer *writer, cJSON *thinking, const char *effort) {
    if (strcmp(effort, "none") == 0) {
        wire_set_count(writer, thinking, "thinkingBudget", 0);
        return;
    }
    char *level = spisor_memory_duplicate_text(effort);
    for (char *at = level; at != NULL && *at != '\0'; at++) {
        *at = ascii_upper(*at);
    }
    wire_set(writer, thinking, "thinkingLevel", level == NULL ? NULL : cJSON_CreateString(level));
    spisor_memory_release(level);
}

/**
 * `thinkingConfig`: `includeThoughts` as the body had it, else true for thinking that is on; the effort's level, and
 * without an effort the budget, 0 for thinking that is off, which is how Gemini turns it off; then the members the body
 * had besides.
 */
static cJSON *encode_thinking(wire_writer *writer, const forebay_ir_request *request) {
    cJSON *thinking = wire_new_object(writer);
    const char *effort = ir_effort_of(request);
    int enabled = request->thinking != NULL && request->thinking->enabled != 0;
    const spisor_value *include = recorded(request->extensions, GEMINI_EXTENSION_INCLUDE_THOUGHTS);
    if (include != NULL) {
        wire_set_value(writer, thinking, "includeThoughts", include, GEMINI_EXTENSION_INCLUDE_THOUGHTS);
    } else if (enabled &&
               !wire_extension_flag_is_set(request->extensions, GEMINI_EXTENSION_INCLUDE_THOUGHTS_IS_ABSENT)) {
        wire_set_flag(writer, thinking, "includeThoughts", 1);
    }
    if (effort != NULL) {
        set_effort(writer, thinking, effort);
    } else if (!enabled) {
        wire_set_count(writer, thinking, "thinkingBudget", 0);
    } else if (request->thinking->has_budget_tokens) {
        wire_set_count(writer, thinking, "thinkingBudget", request->thinking->budget_tokens);
    }
    wire_set_record(writer, thinking, recorded(request->extensions, GEMINI_EXTENSION_THINKING_CONFIG_EXTRA),
                    GEMINI_EXTENSION_THINKING_CONFIG_EXTRA);
    return thinking;
}

static void set_stop_sequences(wire_writer *writer, cJSON *config, const forebay_ir_request *request) {
    cJSON *stop = wire_new_array(writer);
    for (size_t index = 0; index < request->stop_sequence_count; index++) {
        wire_append(writer, stop,
                    writer->status == SPISOR_OK ? cJSON_CreateString(request->stop_sequences[index]) : NULL);
    }
    wire_set(writer, config, "stopSequences", stop);
}

static void set_generation_config(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    cJSON *config = wire_new_object(writer);
    if (request->has_max_tokens) {
        wire_set_count(writer, config, "maxOutputTokens", request->max_tokens);
    }
    if (request->has_temperature) {
        wire_set_number(writer, config, "temperature", request->temperature);
    }
    if (request->has_top_p) {
        wire_set_number(writer, config, "topP", request->top_p);
    }
    if (request->has_top_k) {
        wire_set_count(writer, config, "topK", request->top_k);
    }
    if (request->has_stop_sequences) {
        set_stop_sequences(writer, config, request);
    }
    if (request->thinking != NULL || ir_effort_of(request) != NULL) {
        wire_set(writer, config, "thinkingConfig", encode_thinking(writer, request));
    }
    wire_set_record(writer, config, recorded(request->extensions, GEMINI_EXTENSION_GENERATION_CONFIG_EXTRA),
                    GEMINI_EXTENSION_GENERATION_CONFIG_EXTRA);
    if (cJSON_GetArraySize(config) > 0 ||
        wire_extension_flag_is_set(request->extensions, GEMINI_EXTENSION_EMPTY_GENERATION_CONFIG)) {
        wire_set(writer, wire, "generationConfig", config);
    } else {
        cJSON_Delete(config);
    }
}

cJSON *gemini_encode_request_object(wire_writer *writer, const forebay_ir_request *request) {
    gemini_tool_names names = {NULL, NULL, NULL, 0};
    if (!collect_tool_names(request, &names)) {
        release_tool_names(&names);
        writer->status = SPISOR_OUT_OF_MEMORY;
        return NULL;
    }
    cJSON *wire = wire_new_object(writer);
    wire_set(writer, wire, "contents", encode_contents(writer, request, &names));
    set_system(writer, wire, request);
    set_tools(writer, wire, request);
    set_tool_config(writer, wire, request);
    set_generation_config(writer, wire, request);
    wire_set_extensions(writer, wire, request->extensions, GEMINI_EXTENSION_EXTRA);
    release_tool_names(&names);
    const wire_refusal_reason *both = NULL;
    if (writer->status == SPISOR_OK && wire_extension_flag_is_set(request->extensions, GEMINI_EXTENSION_SNAKE_CASE) &&
        gemini_respell_to_snake_case(wire, &both) == GEMINI_RESPELLING_OUT_OF_MEMORY) {
        writer->status = SPISOR_OUT_OF_MEMORY;
    }
    return wire;
}

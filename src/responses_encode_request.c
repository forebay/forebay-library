#include <string.h>

#include "ir_request.h"
#include "responses_codec.h"

/** The least `max_output_tokens` the format takes. */
#define LEAST_OUTPUT_TOKENS 16u
/** The format wants a name for the answer's schema, which no other format has. */
#define SCHEMA_NAME "answer"
#define OWN_NOTE_PREFIX "$responses."

static const char EXTRA_NOTE[] = ".extra";

static int holds_wire_members(const spisor_entry *entry) {
    size_t length = sizeof EXTRA_NOTE - 1;
    return entry->key_length > length && strcmp(entry->key + entry->key_length - length, EXTRA_NOTE) == 0;
}

/** The type another vendor gave a tool, which the service that read it kept; NULL for none. */
static const char *vendor_type_of(const forebay_ir_tool *tool) {
    const spisor_value *extensions = wire_value_of_kind(tool->extensions, SPISOR_VALUE_RECORD);
    for (size_t index = 0; extensions != NULL && index < extensions->count; index++) {
        const spisor_entry *entry = &extensions->entries[index];
        const spisor_value *type = holds_wire_members(entry) ? wire_extension_of(&entry->value, "type") : NULL;
        if (wire_value_of_kind(type, SPISOR_VALUE_TEXT) != NULL) {
            return type->text;
        }
    }
    return NULL;
}

/** Whether a tool is one its vendor runs itself, which has a type of its own and no schema for a call of it. */
static int is_run_by_its_vendor(const forebay_ir_tool *tool) {
    return tool->input_schema->kind == SPISOR_VALUE_NULL && vendor_type_of(tool) != NULL;
}

static cJSON *encode_tool(wire_writer *writer, const forebay_ir_tool *tool) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "type", "function");
    wire_set_text(writer, wire, "name", tool->name);
    if (tool->description != NULL) {
        wire_set_text(writer, wire, "description", tool->description);
    }
    wire_set_value(writer, wire, "parameters", tool->input_schema, "a tool's input_schema");
    wire_set_flag(writer, wire, "strict", 0);
    return wire;
}

static cJSON *encode_tool_choice(wire_writer *writer, const forebay_ir_tool_choice *choice) {
    if (strcmp(choice->type, "tool") != 0) {
        const char *type = strcmp(choice->type, "any") == 0 ? "required" : choice->type;
        return writer->status == SPISOR_OK ? cJSON_CreateString(type) : NULL;
    }
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "type", "function");
    wire_set_text_or_null(writer, wire, "name", choice->name);
    return wire;
}

static int names_tool(const cJSON *tools, const char *name) {
    const cJSON *tool = NULL;
    cJSON_ArrayForEach(tool, tools) {
        const char *held = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(tool, "name"));
        if (name != NULL && held != NULL && strcmp(held, name) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether a choice can still be made among the tools that are sent. */
static int is_choice_left(const forebay_ir_tool_choice *choice, const cJSON *tools) {
    return choice != NULL && (strcmp(choice->type, "tool") != 0 || names_tool(tools, choice->name));
}

static void set_tools(responses_asking *asking, cJSON *wire, const forebay_ir_request *request) {
    cJSON *tools = wire_new_array(asking->writer);
    for (size_t index = 0; index < request->tool_count; index++) {
        const forebay_ir_tool *tool = &request->tools[index];
        if (is_run_by_its_vendor(tool)) {
            left_out_add(&asking->left, "the tool ", vendor_type_of(tool));
        } else {
            wire_append(asking->writer, tools, encode_tool(asking->writer, tool));
        }
    }
    if (cJSON_GetArraySize(tools) == 0) {
        cJSON_Delete(tools);
        return;
    }
    if (is_choice_left(request->tool_choice, tools)) {
        wire_set(asking->writer, wire, "tool_choice", encode_tool_choice(asking->writer, request->tool_choice));
    }
    wire_set(asking->writer, wire, "tools", tools);
    if (ir_wants_one_call_at_a_time(request)) {
        wire_set_flag(asking->writer, wire, "parallel_tool_calls", 0);
    }
}

static void set_reasoning(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    const char *effort = ir_effort_of(request);
    int is_shown = ir_shows_thinking(request) && (request->thinking == NULL || request->thinking->enabled);
    if (effort == NULL && !is_shown) {
        return;
    }
    cJSON *reasoning = wire_new_object(writer);
    if (effort != NULL) {
        wire_set_text(writer, reasoning, "effort", effort);
    }
    if (is_shown) {
        wire_set_text(writer, reasoning, "summary", "auto");
    }
    wire_set(writer, wire, "reasoning", reasoning);
}

static void set_answer_schema(wire_writer *writer, cJSON *wire, const forebay_ir_request *request) {
    if (ir_output_schema_of(request) == NULL) {
        return;
    }
    cJSON *format = wire_new_object(writer);
    wire_set_text(writer, format, "type", "json_schema");
    wire_set_text(writer, format, "name", SCHEMA_NAME);
    wire_set_value(writer, format, "schema", ir_output_schema_of(request), "output_schema");
    wire_set_flag(writer, format, "strict", 0);
    cJSON *text = wire_new_object(writer);
    wire_set(writer, text, "format", format);
    wire_set(writer, wire, "text", text);
}

/** Sets a sampling number unless it is 1, which counts without it, or the model may think, which refuses it. */
static void set_sampling(responses_asking *asking, cJSON *wire, const char *key, double number, const char *effort) {
    if (number >= 1.0 && number <= 1.0) {
        return;
    }
    if (!asking->takes_sampling && (effort == NULL || strcmp(effort, "none") != 0)) {
        left_out_add(&asking->left, key, " for a model that may think");
    } else {
        wire_set_number(asking->writer, wire, key, number);
    }
}

cJSON *responses_encode_request_object(responses_asking *asking, const forebay_ir_request *request) {
    wire_writer *writer = asking->writer;
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "model", request->model);
    wire_set(writer, wire, "input", responses_encode_input(asking, request));
    set_tools(asking, wire, request);
    if (request->has_max_tokens) {
        wire_set_count(writer, wire, "max_output_tokens",
                       request->max_tokens < LEAST_OUTPUT_TOKENS ? LEAST_OUTPUT_TOKENS : request->max_tokens);
    }
    set_reasoning(writer, wire, request);
    set_answer_schema(writer, wire, request);
    if (request->has_temperature) {
        set_sampling(asking, wire, "temperature", request->temperature, ir_effort_of(request));
    }
    if (request->has_top_p) {
        set_sampling(asking, wire, "top_p", request->top_p, ir_effort_of(request));
    }
    wire_set_flag(writer, wire, "store", 0);
    wire_set_flag(writer, wire, "stream", request->stream);
    wire_set_extensions(writer, wire, request->extensions, NULL);
    left_out_add_members(&asking->left, request, LEFT_OUT_KEEPS_OUTPUT_SCHEMA | LEFT_OUT_KEEPS_ONE_CALL, OWN_NOTE_PREFIX);
    return wire;
}

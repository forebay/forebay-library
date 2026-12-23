#include <string.h>

#include "byte_buffer.h"
#include "gemini_codec.h"
#include "ir_request.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"

static int has_flag(const forebay_ir_block *block, const char *key) {
    return wire_extension_flag_is_set(block->extensions, key);
}

static const spisor_value *recorded(const forebay_ir_block *block, const char *key) {
    return wire_extension_of(block->extensions, key);
}

void gemini_set_part_extra(wire_writer *writer, cJSON *part, const spisor_value *extensions) {
    wire_set_record(writer, part, wire_extension_of(extensions, GEMINI_EXTENSION_PART_EXTRA_RAW),
                    "a block's $partExtraRaw");
}

/** Sets the inner object of a part, its members then the ones it had besides, kept in $innerExtraRaw. */
static void set_inner(wire_writer *writer, cJSON *part, const char *key, cJSON *inner, const forebay_ir_block *block) {
    wire_set_record(writer, inner, recorded(block, GEMINI_EXTENSION_INNER_EXTRA_RAW), "a block's $innerExtraRaw");
    wire_set(writer, part, key, inner);
}

static void set_image(wire_writer *writer, cJSON *part, const forebay_ir_block *image) {
    cJSON *inner = wire_new_object(writer);
    if (image->media_type[0] != '\0' || !has_flag(image, GEMINI_EXTENSION_MIME_TYPE_IS_ABSENT)) {
        wire_set_text(writer, inner, "mimeType", image->media_type);
    }
    if (image->url != NULL) {
        wire_set_text(writer, inner, "fileUri", image->url);
        set_inner(writer, part, "fileData", inner, image);
    } else {
        wire_set_text_or_null(writer, inner, "data", image->data);
        set_inner(writer, part, "inlineData", inner, image);
    }
}

/** A tool use's `args`: left out or null as it was read, else its input, the empty object for a null one. */
static void set_args(wire_writer *writer, cJSON *call, const forebay_ir_block *tool_use) {
    if (has_flag(tool_use, GEMINI_EXTENSION_ARGS_IS_ABSENT)) {
        return;
    }
    if (tool_use->input->kind == SPISOR_VALUE_NULL && !has_flag(tool_use, GEMINI_EXTENSION_ARGS_IS_NULL)) {
        wire_set(writer, call, "args", wire_new_object(writer));
        return;
    }
    wire_set_value(writer, call, "args", tool_use->input, "a tool use's input");
}

static void set_function_call(wire_writer *writer, cJSON *part, const forebay_ir_block *tool_use) {
    cJSON *call = wire_new_object(writer);
    if (!has_flag(tool_use, GEMINI_EXTENSION_ID_FROM_NAME)) {
        wire_set_text(writer, call, "id", tool_use->id);
    }
    wire_set_text(writer, call, "name", tool_use->name);
    set_args(writer, call, tool_use);
    set_inner(writer, part, "functionCall", call, tool_use);
}

/** Appends a block's part written as JSON text, as a result's content that is not one plain text says it. */
static void append_part_text(wire_writer *writer, byte_buffer *text, const forebay_ir_block *block) {
    cJSON *part = gemini_encode_part(writer, block, NULL);
    char *json = part == NULL ? NULL : spisor_json_stringify(part);
    cJSON_Delete(part);
    if (json == NULL || !byte_buffer_append(text, json, strlen(json))) {
        if (writer->status == SPISOR_OK) {
            writer->status = SPISOR_OUT_OF_MEMORY;
        }
    }
    spisor_memory_release(json);
}

/** A tool result's content as one text: its text blocks' texts, and every other block's part as JSON, joined. */
static void set_result_text(wire_writer *writer, cJSON *response, const forebay_ir_block *result) {
    if (result->content_count == 1 && wire_is_plain_text(&result->content[0])) {
        wire_set_text(writer, response, "result", result->content[0].text);
        return;
    }
    byte_buffer text = {NULL, 0, 0};
    for (size_t index = 0; index < result->content_count && writer->status == SPISOR_OK; index++) {
        const forebay_ir_block *block = &result->content[index];
        if (block->kind == FOREBAY_IR_BLOCK_TEXT) {
            if (!byte_buffer_append(&text, block->text, strlen(block->text))) {
                writer->status = SPISOR_OUT_OF_MEMORY;
            }
        } else {
            append_part_text(writer, &text, block);
        }
    }
    if (writer->status == SPISOR_OK && !byte_buffer_append(&text, "", 1)) {
        writer->status = SPISOR_OUT_OF_MEMORY;
    }
    if (writer->status == SPISOR_OK) {
        wire_set_text(writer, response, "result", (const char *)text.bytes);
    }
    spisor_memory_release(text.bytes);
}

static void set_response(wire_writer *writer, cJSON *call, const forebay_ir_block *result) {
    if (has_flag(result, GEMINI_EXTENSION_RESPONSE_IS_ABSENT)) {
        return;
    }
    const spisor_value *raw = recorded(result, GEMINI_EXTENSION_RESPONSE_RAW);
    if (raw != NULL) {
        wire_set_value(writer, call, "response", raw, GEMINI_EXTENSION_RESPONSE_RAW);
        return;
    }
    cJSON *response = wire_new_object(writer);
    set_result_text(writer, response, result);
    if (result->has_is_error) {
        wire_set_flag(writer, response, "isError", result->is_error);
    }
    wire_set(writer, call, "response", response);
}

/** The name an unpaired result's id gives: all of it, or for one read from a name all before its `#<ordinal>`. */
static void set_name_of_id(wire_writer *writer, cJSON *call, const char *id, int id_from_name) {
    const char *mark = id_from_name ? strrchr(id, '#') : NULL;
    if (mark == NULL) {
        wire_set_text(writer, call, "name", id);
        return;
    }
    char *name = writer->status == SPISOR_OK ? spisor_memory_allocate((size_t)(mark - id) + 1) : NULL;
    if (name != NULL) {
        memcpy(name, id, (size_t)(mark - id));
        name[mark - id] = '\0';
    }
    wire_set(writer, call, "name", name == NULL ? NULL : cJSON_CreateString(name));
    spisor_memory_release(name);
}

/**
 * A function response's name: its own, as `$nameRaw` keeps it, or none where `$nameIsAbsent` says the body had none;
 * for a result of another format, the name of the tool use of its id in the request, else its id, all before the
 * `#<ordinal>` of one read from a name.
 */
static void set_response_name(wire_writer *writer, cJSON *call, const forebay_ir_block *result,
                              const gemini_tool_names *names, int id_from_name) {
    const spisor_value *raw_name = recorded(result, GEMINI_EXTENSION_NAME_RAW);
    const char *paired = gemini_tool_name_of(names, result->tool_use_id);
    if (raw_name != NULL) {
        wire_set_value(writer, call, "name", raw_name, GEMINI_EXTENSION_NAME_RAW);
    } else if (has_flag(result, GEMINI_EXTENSION_NAME_IS_ABSENT)) {
        return;
    } else if (paired != NULL) {
        wire_set_text(writer, call, "name", paired);
    } else {
        set_name_of_id(writer, call, result->tool_use_id, id_from_name);
    }
}

static void set_function_response(wire_writer *writer, cJSON *part, const forebay_ir_block *result,
                                  const gemini_tool_names *names) {
    cJSON *call = wire_new_object(writer);
    int id_from_name = has_flag(result, GEMINI_EXTENSION_ID_FROM_NAME) ||
                       gemini_tool_id_is_from_name(names, result->tool_use_id);
    if (!id_from_name) {
        wire_set_text(writer, call, "id", result->tool_use_id);
    }
    set_response_name(writer, call, result, names, id_from_name);
    set_response(writer, call, result);
    set_inner(writer, part, "functionResponse", call, result);
}

static void set_thought(wire_writer *writer, cJSON *part, const forebay_ir_block *thinking) {
    wire_set_flag(writer, part, "thought", 1);
    if (!has_flag(thinking, GEMINI_EXTENSION_TEXT_IS_ABSENT)) {
        wire_set_text(writer, part, "text", thinking->text);
    }
    if (thinking->signature != NULL) {
        wire_set_text(writer, part, "thoughtSignature", thinking->signature);
    }
}

cJSON *gemini_encode_part(wire_writer *writer, const forebay_ir_block *block, const gemini_tool_names *names) {
    if (block->kind == FOREBAY_IR_BLOCK_UNKNOWN) {
        return wire_json_of(writer, block->raw, "an unknown block's raw");
    }
    cJSON *part = wire_new_object(writer);
    switch (block->kind) {
    case FOREBAY_IR_BLOCK_TEXT:
        wire_set_text(writer, part, "text", block->text);
        break;
    case FOREBAY_IR_BLOCK_IMAGE:
        set_image(writer, part, block);
        break;
    case FOREBAY_IR_BLOCK_TOOL_USE:
        set_function_call(writer, part, block);
        break;
    case FOREBAY_IR_BLOCK_TOOL_RESULT:
        set_function_response(writer, part, block, names);
        break;
    default:
        set_thought(writer, part, block);
        break;
    }
    gemini_set_part_extra(writer, part, block->extensions);
    return part;
}

cJSON *gemini_encode_parts(wire_writer *writer, const forebay_ir_block *blocks, size_t count,
                           const gemini_tool_names *names) {
    cJSON *parts = wire_new_array(writer);
    for (size_t index = 0; index < count; index++) {
        if (!ir_is_noted_thinking(&blocks[index])) {
            wire_append(writer, parts, gemini_encode_part(writer, &blocks[index], names));
        }
    }
    return parts;
}

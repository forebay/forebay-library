#include <string.h>

#include "data_url.h"
#include "openai_codec.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"

static cJSON *encode_image(wire_writer *writer, const forebay_ir_block *image) {
    cJSON *image_url = wire_new_object(writer);
    if (image->data != NULL) {
        char *url = data_url_join(image->media_type, image->data);
        wire_set(writer, image_url, "url", url == NULL ? NULL : cJSON_CreateString(url));
        spisor_memory_release(url);
    } else if (image->url != NULL) {
        wire_set_text(writer, image_url, "url", image->url);
    }
    wire_set_record(writer, image_url, wire_extension_of(image->extensions, OPENAI_EXTENSION_IMAGE_URL_RAW),
                    "an image's $imageUrlRaw");
    cJSON *part = wire_new_object(writer);
    wire_set_text(writer, part, "type", "image_url");
    wire_set(writer, part, "image_url", image_url);
    return part;
}

/** The content part of a block that has_part_shape accepts. */
static cJSON *encode_part(wire_writer *writer, const forebay_ir_block *block) {
    if (block->kind == FOREBAY_IR_BLOCK_TEXT) {
        cJSON *part = wire_new_object(writer);
        wire_set_text(writer, part, "type", "text");
        wire_set_text(writer, part, "text", block->text);
        return part;
    }
    if (block->kind == FOREBAY_IR_BLOCK_IMAGE) {
        return encode_image(writer, block);
    }
    if (block->kind == FOREBAY_IR_BLOCK_UNKNOWN) {
        return wire_json_of(writer, block->raw, "an unknown block's raw");
    }
    return NULL;
}

static int has_part_shape(const forebay_ir_block *block) {
    return block->kind == FOREBAY_IR_BLOCK_TEXT || block->kind == FOREBAY_IR_BLOCK_IMAGE ||
           block->kind == FOREBAY_IR_BLOCK_UNKNOWN;
}

cJSON *openai_encode_parts(wire_writer *writer, const forebay_ir_block *blocks, size_t count) {
    cJSON *parts = wire_new_array(writer);
    for (size_t index = 0; index < count; index++) {
        if (has_part_shape(&blocks[index])) {
            wire_append(writer, parts, encode_part(writer, &blocks[index]));
        }
    }
    return parts;
}

static cJSON *encode_tool_call(wire_writer *writer, const forebay_ir_block *tool_use) {
    cJSON *input = wire_json_of(writer, tool_use->input, "a tool use's input");
    char *arguments = input == NULL ? NULL : spisor_json_stringify(input);
    cJSON_Delete(input);
    cJSON *function = wire_new_object(writer);
    wire_set_text(writer, function, "name", tool_use->name);
    wire_set(writer, function, "arguments", arguments == NULL ? NULL : cJSON_CreateString(arguments));
    spisor_memory_release(arguments);
    cJSON *call = wire_new_object(writer);
    wire_set_text(writer, call, "id", tool_use->id);
    wire_set_text(writer, call, "type", "function");
    wire_set(writer, call, "function", function);
    return call;
}

/** The first thinking block, whose text is the message's `reasoning_content`; NULL for none. */
static const forebay_ir_block *reasoning_of(const forebay_ir_block *blocks, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (blocks[index].kind == FOREBAY_IR_BLOCK_THINKING) {
            return &blocks[index];
        }
    }
    return NULL;
}

/** The blocks written as `content`: every one but the reasoning and the tool uses. */
static size_t content_count_of(const forebay_ir_block *blocks, size_t count, const forebay_ir_block *reasoning,
                               const forebay_ir_block **only) {
    size_t content = 0;
    for (size_t index = 0; index < count; index++) {
        if (&blocks[index] != reasoning && blocks[index].kind != FOREBAY_IR_BLOCK_TOOL_USE) {
            *only = &blocks[index];
            content++;
        }
    }
    return content;
}

static size_t tool_use_count(const forebay_ir_block *blocks, size_t count) {
    size_t tool_uses = 0;
    for (size_t index = 0; index < count; index++) {
        tool_uses += blocks[index].kind == FOREBAY_IR_BLOCK_TOOL_USE ? 1u : 0u;
    }
    return tool_uses;
}

static void set_tool_calls(wire_writer *writer, cJSON *message, const forebay_ir_block *blocks, size_t count) {
    if (tool_use_count(blocks, count) == 0) {
        return;
    }
    cJSON *calls = wire_new_array(writer);
    for (size_t index = 0; index < count; index++) {
        if (blocks[index].kind == FOREBAY_IR_BLOCK_TOOL_USE) {
            wire_append(writer, calls, encode_tool_call(writer, &blocks[index]));
        }
    }
    wire_set(writer, message, "tool_calls", calls);
}

/** Sets `content` to every block but `reasoning` and the tool uses, as openai_set_content writes them. */
static void set_content_without(wire_writer *writer, cJSON *wire, const forebay_ir_block *blocks, size_t count,
                                const forebay_ir_block *reasoning, int as_string, openai_empty_content empty) {
    const forebay_ir_block *only = NULL;
    size_t content = content_count_of(blocks, count, reasoning, &only);
    if (content == 0 && empty == OPENAI_EMPTY_LEFT_OUT) {
        return;
    }
    if (content == 0 && empty == OPENAI_EMPTY_AS_NULL) {
        wire_set(writer, wire, "content", writer->status == SPISOR_OK ? cJSON_CreateNull() : NULL);
    } else if (as_string && content == 1 && wire_is_plain_text(only)) {
        wire_set_text(writer, wire, "content", only->text);
    } else {
        wire_set(writer, wire, "content", openai_encode_parts(writer, blocks, count));
    }
}

void openai_set_content(wire_writer *writer, cJSON *wire, const forebay_ir_block *blocks, size_t count, int as_string,
                        openai_empty_content empty) {
    set_content_without(writer, wire, blocks, count, NULL, as_string, empty);
}

openai_empty_content openai_empty_content_of(const spisor_value *extensions, openai_empty_content otherwise) {
    if (wire_extension_flag_is_set(extensions, OPENAI_EXTENSION_CONTENT_IS_ABSENT)) {
        return OPENAI_EMPTY_LEFT_OUT;
    }
    return wire_extension_flag_is_set(extensions, OPENAI_EXTENSION_CONTENT_IS_NULL) ? OPENAI_EMPTY_AS_NULL : otherwise;
}

void openai_set_assistant_members(wire_writer *writer, cJSON *message, const forebay_ir_block *blocks, size_t count,
                                  int as_string, openai_empty_content empty) {
    const forebay_ir_block *reasoning = reasoning_of(blocks, count);
    if (reasoning != NULL) {
        wire_set_text(writer, message, "reasoning_content", reasoning->text);
    }
    set_content_without(writer, message, blocks, count, reasoning, as_string, empty);
    set_tool_calls(writer, message, blocks, count);
}

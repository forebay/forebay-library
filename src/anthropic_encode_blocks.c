#include "anthropic_encode.h"

void anthropic_set_content(wire_writer *writer, cJSON *object, const char *key, const spisor_value *extensions,
                           const char *string_flag, const forebay_ir_block *blocks, size_t count) {
    if (wire_is_written_as_string(extensions, string_flag, blocks, count)) {
        wire_set_text(writer, object, key, blocks[0].text);
    } else {
        wire_set(writer, object, key, anthropic_encode_block_list(writer, blocks, count));
    }
}

static cJSON *encode_image(wire_writer *writer, const forebay_ir_block *image) {
    cJSON *wire = wire_new_object(writer);
    const spisor_value *raw_source =
        wire_value_of_kind(wire_extension_of(image->extensions, ANTHROPIC_EXTENSION_IMAGE_SOURCE_RAW),
                           SPISOR_VALUE_RECORD);
    wire_set_text(writer, wire, "type", "image");
    if (raw_source != NULL) {
        wire_set_value(writer, wire, "source", raw_source, "an image's source");
    } else if (image->data != NULL || image->url != NULL) {
        cJSON *source = wire_new_object(writer);
        wire_set_text(writer, source, "type", image->data != NULL ? "base64" : "url");
        if (image->data != NULL) {
            wire_set_text(writer, source, "media_type", image->media_type);
            wire_set_text(writer, source, "data", image->data);
        } else {
            wire_set_text(writer, source, "url", image->url);
        }
        wire_set(writer, wire, "source", source);
    }
    return wire;
}

static cJSON *encode_tool_result(wire_writer *writer, const forebay_ir_block *result) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "type", "tool_result");
    wire_set_text(writer, wire, "tool_use_id", result->tool_use_id);
    anthropic_set_content(writer, wire, "content", result->extensions, ANTHROPIC_EXTENSION_CONTENT_IS_STRING,
                          result->content, result->content_count);
    if (result->has_is_error) {
        wire_set_flag(writer, wire, "is_error", result->is_error);
    }
    return wire;
}

static cJSON *encode_thinking(wire_writer *writer, const forebay_ir_block *thinking) {
    cJSON *wire = wire_new_object(writer);
    if (wire_extension_flag_is_set(thinking->extensions, ANTHROPIC_EXTENSION_REDACTED)) {
        wire_set_text(writer, wire, "type", "redacted_thinking");
        const spisor_value *data = wire_extension_of(thinking->extensions, ANTHROPIC_EXTENSION_REDACTED_DATA);
        if (data != NULL) {
            wire_set_value(writer, wire, "data", data, "a redacted thinking block's data");
        }
        return wire;
    }
    wire_set_text(writer, wire, "type", "thinking");
    wire_set_text(writer, wire, "thinking", thinking->text);
    if (thinking->signature != NULL) {
        wire_set_text(writer, wire, "signature", thinking->signature);
    }
    return wire;
}

static cJSON *encode_block_body(wire_writer *writer, const forebay_ir_block *block) {
    cJSON *wire = NULL;
    switch (block->kind) {
    case FOREBAY_IR_BLOCK_IMAGE:
        return encode_image(writer, block);
    case FOREBAY_IR_BLOCK_TOOL_RESULT:
        return encode_tool_result(writer, block);
    case FOREBAY_IR_BLOCK_THINKING:
        return encode_thinking(writer, block);
    case FOREBAY_IR_BLOCK_TOOL_USE:
        wire = wire_new_object(writer);
        wire_set_text(writer, wire, "type", "tool_use");
        wire_set_text(writer, wire, "id", block->id);
        wire_set_text(writer, wire, "name", block->name);
        wire_set_value(writer, wire, "input", block->input, "a tool use's input");
        return wire;
    default:
        wire = wire_new_object(writer);
        wire_set_text(writer, wire, "type", "text");
        wire_set_text(writer, wire, "text", block->text);
        return wire;
    }
}

static void encode_cache_control(wire_writer *writer, const forebay_ir_block *block, cJSON *wire) {
    if (block->cache_control == NULL) {
        return;
    }
    cJSON *cache_control = wire_new_object(writer);
    wire_set_text(writer, cache_control, "type", block->cache_control);
    wire_set_record(writer, cache_control,
                    wire_extension_of(block->extensions, ANTHROPIC_EXTENSION_CACHE_CONTROL_EXTRA),
                    "a block's cache control extra");
    wire_set(writer, wire, "cache_control", cache_control);
}

static cJSON *encode_block(wire_writer *writer, const forebay_ir_block *block) {
    if (block->kind == FOREBAY_IR_BLOCK_UNKNOWN) {
        cJSON *wire = wire_new_object(writer);
        wire_set_record(writer, wire, block->raw, "an unknown block's raw");
        return wire;
    }
    cJSON *wire = encode_block_body(writer, block);
    encode_cache_control(writer, block, wire);
    wire_set_extensions(writer, wire, block->extensions, ANTHROPIC_EXTENSION_EXTRA);
    return wire;
}

cJSON *anthropic_encode_block_list(wire_writer *writer, const forebay_ir_block *blocks, size_t count) {
    cJSON *list = wire_new_array(writer);
    for (size_t index = 0; index < count; index++) {
        wire_append(writer, list, encode_block(writer, &blocks[index]));
    }
    return list;
}

#include <string.h>

#include "data_url.h"
#include "ir_request.h"
#include "openai_codec.h"
#include "spisor/allocation.h"
#include "naula/json.h"
#include "spisor/json_write.h"

static const char OWN_NOTE_PREFIX[] = "$openai.";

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
    wire_set_extensions(writer, part, image->extensions, OPENAI_EXTENSION_EXTRA);
    return part;
}

/** The content part of a block that has_part_shape accepts. */
static cJSON *encode_part(wire_writer *writer, const forebay_ir_block *block) {
    if (block->kind == FOREBAY_IR_BLOCK_TEXT) {
        cJSON *part = wire_new_object(writer);
        wire_set_text(writer, part, "type", "text");
        wire_set_text(writer, part, "text", block->text);
        wire_set_extensions(writer, part, block->extensions, OPENAI_EXTENSION_EXTRA);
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

static int is_own_note(const spisor_entry *entry) {
    size_t prefix_length = sizeof OWN_NOTE_PREFIX - 1;
    return entry->key_length >= prefix_length && memcmp(entry->key, OWN_NOTE_PREFIX, prefix_length) == 0;
}

int openai_is_plain_text(const forebay_ir_block *block) {
    if (block->kind != FOREBAY_IR_BLOCK_TEXT) {
        return 0;
    }
    const spisor_value *extensions = wire_value_of_kind(block->extensions, SPISOR_VALUE_RECORD);
    for (size_t index = 0; extensions != NULL && index < extensions->count; index++) {
        const spisor_entry *entry = &extensions->entries[index];
        if (entry->key[0] != '$' || is_own_note(entry)) {
            return 0;
        }
    }
    return 1;
}

/** The text of a tool call's input, the arguments text it was read from while that still reads as the same input. */
static char *arguments_of(wire_writer *writer, const forebay_ir_block *tool_use) {
    cJSON *input = wire_json_of(writer, tool_use->input, "a tool use's input");
    char *arguments = input == NULL ? NULL : spisor_json_stringify(input);
    cJSON_Delete(input);
    const spisor_value *raw =
        wire_value_of_kind(wire_extension_of(tool_use->extensions, OPENAI_EXTENSION_ARGUMENTS_RAW), SPISOR_VALUE_TEXT);
    if (arguments == NULL || raw == NULL) {
        return arguments;
    }
    int out_of_memory = 0;
    char *read_again = NULL;
    if (raw->length == 0) {
        read_again = spisor_memory_duplicate_text("{}");
        out_of_memory = read_again == NULL;
    } else {
        cJSON *parsed = NULL;
        const char *reason = NULL;
        out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)raw->text, raw->length, &parsed,
                                                        &reason) == NAULA_OUT_OF_MEMORY;
        read_again = parsed == NULL ? NULL : spisor_json_stringify(parsed);
        out_of_memory |= parsed != NULL && read_again == NULL;
        cJSON_Delete(parsed);
    }
    if (read_again != NULL && strcmp(read_again, arguments) == 0) {
        spisor_memory_release(arguments);
        arguments = spisor_memory_duplicate_text(raw->text);
    }
    spisor_memory_release(read_again);
    if (out_of_memory) {
        spisor_memory_release(arguments);
        return NULL;
    }
    return arguments;
}

static cJSON *encode_tool_call(wire_writer *writer, const forebay_ir_block *tool_use) {
    char *arguments = arguments_of(writer, tool_use);
    cJSON *function = wire_new_object(writer);
    wire_set_text(writer, function, "name", tool_use->name);
    wire_set(writer, function, "arguments", arguments == NULL ? NULL : cJSON_CreateString(arguments));
    spisor_memory_release(arguments);
    wire_set_record(writer, function, wire_extension_of(tool_use->extensions, OPENAI_EXTENSION_FUNCTION_EXTRA_RAW),
                    "a tool call's $functionExtraRaw");
    cJSON *call = wire_new_object(writer);
    wire_set_text(writer, call, "id", tool_use->id);
    wire_set_text(writer, call, "type", "function");
    wire_set(writer, call, "function", function);
    wire_set_extensions(writer, call, tool_use->extensions, OPENAI_EXTENSION_EXTRA);
    return call;
}

static int is_empty_note(const forebay_ir_block *block) {
    return ir_is_noted_thinking(block) && block->text[0] == '\0';
}

/** The first thinking block that says anything or is no other service's note, the message's `reasoning_content`; NULL for none. */
static const forebay_ir_block *reasoning_of(const forebay_ir_block *blocks, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (blocks[index].kind == FOREBAY_IR_BLOCK_THINKING && !is_empty_note(&blocks[index])) {
            return &blocks[index];
        }
    }
    return NULL;
}

static int is_content(const forebay_ir_block *block, const forebay_ir_block *reasoning) {
    return block != reasoning && block->kind != FOREBAY_IR_BLOCK_TOOL_USE;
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

/** Whether the content blocks are written as one string under `rule`; `*length` is then the string's length. */
static int is_string_content(const forebay_ir_block *blocks, size_t count, const forebay_ir_block *reasoning,
                             openai_string_rule rule, size_t *length) {
    size_t content = 0;
    *length = 0;
    for (size_t index = 0; index < count; index++) {
        if (!is_content(&blocks[index], reasoning)) {
            continue;
        }
        if (!openai_is_plain_text(&blocks[index])) {
            return 0;
        }
        content++;
        *length += strlen(blocks[index].text);
    }
    return content > 0 && (rule == OPENAI_STRING_ALL_PLAIN || (rule == OPENAI_STRING_ONE_PLAIN && content == 1));
}

static cJSON *joined_text(wire_writer *writer, const forebay_ir_block *blocks, size_t count,
                          const forebay_ir_block *reasoning, size_t length) {
    char *text = writer->status == SPISOR_OK ? spisor_memory_allocate(length + 1) : NULL;
    if (text == NULL) {
        return NULL;
    }
    size_t at = 0;
    for (size_t index = 0; index < count; index++) {
        if (is_content(&blocks[index], reasoning)) {
            size_t part_length = strlen(blocks[index].text);
            memcpy(text + at, blocks[index].text, part_length);
            at += part_length;
        }
    }
    text[at] = '\0';
    cJSON *string = cJSON_CreateString(text);
    spisor_memory_release(text);
    return string;
}

static size_t content_count_of(const forebay_ir_block *blocks, size_t count, const forebay_ir_block *reasoning) {
    size_t content = 0;
    for (size_t index = 0; index < count; index++) {
        content += is_content(&blocks[index], reasoning) ? 1u : 0u;
    }
    return content;
}

/** Sets `content` to every block but `reasoning` and the tool uses, as openai_set_content writes them. */
static void set_content_without(wire_writer *writer, cJSON *wire, const forebay_ir_block *blocks, size_t count,
                                const forebay_ir_block *reasoning, openai_string_rule rule,
                                openai_empty_content empty) {
    size_t length = 0;
    if (content_count_of(blocks, count, reasoning) == 0 && empty == OPENAI_EMPTY_LEFT_OUT) {
        return;
    }
    if (content_count_of(blocks, count, reasoning) == 0 && empty == OPENAI_EMPTY_AS_NULL) {
        wire_set(writer, wire, "content", writer->status == SPISOR_OK ? cJSON_CreateNull() : NULL);
    } else if (is_string_content(blocks, count, reasoning, rule, &length)) {
        wire_set(writer, wire, "content", joined_text(writer, blocks, count, reasoning, length));
    } else {
        wire_set(writer, wire, "content", openai_encode_parts(writer, blocks, count));
    }
}

void openai_set_content(wire_writer *writer, cJSON *wire, const forebay_ir_block *blocks, size_t count,
                        openai_string_rule rule, openai_empty_content empty) {
    set_content_without(writer, wire, blocks, count, NULL, rule, empty);
}

openai_empty_content openai_empty_content_of(const spisor_value *extensions, openai_empty_content otherwise) {
    if (wire_extension_flag_is_set(extensions, OPENAI_EXTENSION_CONTENT_IS_ABSENT)) {
        return OPENAI_EMPTY_LEFT_OUT;
    }
    if (wire_extension_flag_is_set(extensions, OPENAI_EXTENSION_CONTENT_IS_PARTS)) {
        return OPENAI_EMPTY_AS_PARTS;
    }
    return wire_extension_flag_is_set(extensions, OPENAI_EXTENSION_CONTENT_IS_NULL) ? OPENAI_EMPTY_AS_NULL : otherwise;
}

void openai_set_assistant_members(wire_writer *writer, cJSON *message, const forebay_ir_block *blocks, size_t count,
                                  openai_string_rule rule, openai_empty_content empty) {
    const forebay_ir_block *reasoning = reasoning_of(blocks, count);
    if (reasoning != NULL) {
        wire_set_text(writer, message, "reasoning_content", reasoning->text);
    }
    set_content_without(writer, message, blocks, count, reasoning, rule, empty);
    set_tool_calls(writer, message, blocks, count);
}

#include <string.h>

#include "data_url.h"
#include "openai_codec.h"
#include "spisor/allocation.h"
#include "naula/json.h"
#include "spisor/json_write.h"
#include "wire_read.h"

/** $imageUrlRaw. */
#define IMAGE_TRANSLATOR_KEYS 1
/** $argumentsRaw and $functionExtraRaw. */
#define TOOL_CALL_TRANSLATOR_KEYS 2

static const char *const IMAGE_URL_CONSUMED[] = {"url"};
static const char *const TEXT_PART_CONSUMED[] = {"type", "text"};
static const char *const IMAGE_PART_CONSUMED[] = {"type", "image_url"};
static const char *const TOOL_CALL_CONSUMED[] = {"id", "type", "function"};
static const char *const CALL_FUNCTION_CONSUMED[] = {"name", "arguments"};

static void decode_image_url(wire_reader *reader, const cJSON *image_url, forebay_ir_block *block) {
    const char *url = wire_string(wire_member(image_url, "url"));
    size_t media_type_length = 0;
    const char *data = NULL;
    if (data_url_split(url, &media_type_length, &data)) {
        char *media_type = wire_take(reader, media_type_length + 1, 1);
        if (media_type != NULL) {
            memcpy(media_type, url + strlen("data:"), media_type_length);
            block->media_type = media_type;
        }
        block->data = wire_copy_text(reader, data);
    } else {
        block->url = wire_copy_text(reader, url);
    }
}

static void decode_image(wire_reader *reader, const cJSON *part, forebay_ir_block *block) {
    block->kind = FOREBAY_IR_BLOCK_IMAGE;
    block->media_type = "";
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, IMAGE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(part));
    const cJSON *image_url = wire_map(wire_member(part, "image_url"));
    if (image_url != NULL) {
        decode_image_url(reader, image_url, block);
        const spisor_value *extra_record =
            wire_record_of_unconsumed(reader, image_url, WIRE_KEYS_OF(IMAGE_URL_CONSUMED));
        if (extra_record != NULL) {
            wire_extensions_put_value(reader, &extensions, OPENAI_EXTENSION_IMAGE_URL_RAW, extra_record);
        }
    }
    wire_extensions_put_unconsumed(reader, &extensions, part, WIRE_KEYS_OF(IMAGE_PART_CONSUMED));
    block->extensions = wire_extensions_finish(reader, &extensions);
}

static void decode_text(wire_reader *reader, const cJSON *part, forebay_ir_block *block) {
    block->kind = FOREBAY_IR_BLOCK_TEXT;
    block->text = wire_copy_text(reader, wire_string_or_empty(wire_member(part, "text")));
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, 0, (size_t)cJSON_GetArraySize(part));
    wire_extensions_put_unconsumed(reader, &extensions, part, WIRE_KEYS_OF(TEXT_PART_CONSUMED));
    block->extensions = wire_extensions_finish(reader, &extensions);
}

static void decode_part(wire_reader *reader, const cJSON *part, forebay_ir_block *block) {
    const char *type = wire_string(wire_member(part, "type"));
    if (type != NULL && strcmp(type, "text") == 0) {
        decode_text(reader, part, block);
    } else if (type != NULL && strcmp(type, "image_url") == 0) {
        decode_image(reader, part, block);
    } else {
        block->kind = FOREBAY_IR_BLOCK_UNKNOWN;
        block->raw = wire_copy_value(reader, part);
    }
}

size_t openai_content_block_count(const cJSON *content) {
    if (cJSON_IsString(content)) {
        return 1;
    }
    return wire_map_count(wire_list(content));
}

openai_content_shape openai_decode_content(wire_reader *reader, const cJSON *content, forebay_ir_block *blocks) {
    if (cJSON_IsString(content)) {
        blocks[0].kind = FOREBAY_IR_BLOCK_TEXT;
        blocks[0].text = wire_copy_text(reader, content->valuestring);
        return OPENAI_CONTENT_STRING;
    }
    if (content == NULL) {
        return OPENAI_CONTENT_ABSENT;
    }
    if (cJSON_IsNull(content)) {
        return OPENAI_CONTENT_NULL;
    }
    const cJSON *parts = wire_list(content);
    size_t count = wire_map_count(parts);
    const cJSON *part = NULL;
    for (size_t index = 0; index < count; index++) {
        part = wire_next_map(parts, part);
        decode_part(reader, part, &blocks[index]);
    }
    return OPENAI_CONTENT_PARTS;
}

/**
 * The input of a tool call's arguments text, read as JSON, "" the empty object a tool called with no arguments gets;
 * NULL, the reading refused, for text that is no JSON this library can read.
 */
static const spisor_value *decode_arguments(body_reading *reading, const char *arguments) {
    if (arguments[0] == '\0') {
        spisor_value *empty = wire_take(&reading->reader, 1, sizeof *empty);
        if (empty != NULL) {
            empty->kind = SPISOR_VALUE_RECORD;
        }
        return empty;
    }
    cJSON *parsed = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)arguments, strlen(arguments), &parsed,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    if (parsed == NULL) {
        reading->reader.out_of_memory |= out_of_memory;
        if (!out_of_memory) {
            reading->refused = openai_unreadable_arguments();
        }
        return NULL;
    }
    const spisor_value *input = wire_copy_value(&reading->reader, parsed);
    cJSON_Delete(parsed);
    return input;
}

/** Whether the arguments text differs from the compact JSON of the input it read as, so writing needs it kept. */
static int arguments_differ(wire_reader *reader, const char *arguments, const spisor_value *input) {
    if (input == NULL || arguments[0] == '\0') {
        return arguments[0] == '\0';
    }
    cJSON *parsed = NULL;
    const char *reason = NULL;
    naula_json_parse_keeping_last_value((const uint8_t *)arguments, strlen(arguments), &parsed, &reason);
    char *compact = parsed == NULL ? NULL : spisor_json_stringify(parsed);
    cJSON_Delete(parsed);
    if (compact == NULL) {
        reader->out_of_memory = 1;
        return 0;
    }
    int differ = strcmp(compact, arguments) != 0;
    spisor_memory_release(compact);
    return differ;
}

static void decode_tool_call(body_reading *reading, const cJSON *call, forebay_ir_block *block) {
    wire_reader *reader = &reading->reader;
    const cJSON *function = wire_map(wire_member(call, "function"));
    const char *arguments = wire_string(wire_member(function, "arguments"));
    block->kind = FOREBAY_IR_BLOCK_TOOL_USE;
    block->id = wire_copy_text(reader, wire_string_or_empty(wire_member(call, "id")));
    block->name = wire_copy_text(reader, wire_string_or_empty(wire_member(function, "name")));
    block->input = arguments == NULL ? wire_null_value() : decode_arguments(reading, arguments);
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, TOOL_CALL_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(call));
    if (arguments != NULL && block->input != NULL && arguments_differ(reader, arguments, block->input)) {
        wire_extensions_put_json(reader, &extensions, OPENAI_EXTENSION_ARGUMENTS_RAW,
                                 wire_member(function, "arguments"));
    }
    const spisor_value *function_extra =
        function == NULL ? NULL : wire_record_of_unconsumed(reader, function, WIRE_KEYS_OF(CALL_FUNCTION_CONSUMED));
    if (function_extra != NULL) {
        wire_extensions_put_value(reader, &extensions, OPENAI_EXTENSION_FUNCTION_EXTRA_RAW, function_extra);
    }
    wire_extensions_put_unconsumed(reader, &extensions, call, WIRE_KEYS_OF(TOOL_CALL_CONSUMED));
    block->extensions = wire_extensions_finish(reader, &extensions);
}

openai_content_shape openai_decode_message_blocks(body_reading *reading, const cJSON *message,
                                                  const forebay_ir_block **blocks, size_t *count) {
    wire_reader *reader = &reading->reader;
    const char *reasoning = wire_string(wire_member(message, "reasoning_content"));
    const cJSON *content = wire_member(message, "content");
    const cJSON *tool_calls = wire_list(wire_member(message, "tool_calls"));
    size_t thinking_count = reasoning == NULL ? 0 : 1;
    size_t content_count = openai_content_block_count(content);
    size_t total = thinking_count + content_count + wire_map_count(tool_calls);
    forebay_ir_block *taken = wire_take(reader, total, sizeof *taken);
    *blocks = taken;
    *count = taken == NULL ? 0 : total;
    if (taken == NULL) {
        return OPENAI_CONTENT_PARTS;
    }
    if (reasoning != NULL) {
        taken[0].kind = FOREBAY_IR_BLOCK_THINKING;
        taken[0].text = wire_copy_text(reader, reasoning);
    }
    openai_content_shape shape = openai_decode_content(reader, content, taken + thinking_count);
    const cJSON *call = NULL;
    for (size_t index = thinking_count + content_count; index < total; index++) {
        call = wire_next_map(tool_calls, call);
        decode_tool_call(reading, call, &taken[index]);
    }
    return shape;
}

#include <string.h>

#include "gemini_codec.h"
#include "spisor/allocation.h"
#include "spisor/json_kind.h"
#include "spisor/json_write.h"
#include "wire_read.h"

/**
 * The most notes a block gets: $idFromName or $nameRaw, an $args, $response or $mimeType note, $partExtraRaw and
 * $innerExtraRaw.
 */
#define BLOCK_TRANSLATOR_KEYS 4

static const char *const FUNCTION_CALL_PART[] = {"functionCall"};
static const char *const FUNCTION_RESPONSE_PART[] = {"functionResponse"};
static const char *const INLINE_DATA_PART[] = {"inlineData"};
static const char *const FILE_DATA_PART[] = {"fileData"};
static const char *const THOUGHT_PART[] = {"thought", "text", "thoughtSignature"};
static const char *const TEXT_PART[] = {"text"};

static const char *const FUNCTION_CALL_READ[] = {"id", "name", "args"};
static const char *const FUNCTION_RESPONSE_READ[] = {"id", "name", "response"};
static const char *const INLINE_DATA_READ[] = {"mimeType", "data"};
static const char *const FILE_DATA_READ[] = {"mimeType", "fileUri"};

gemini_part_kind gemini_part_kind_of(const cJSON *part) {
    if (wire_map(wire_member(part, "functionCall")) != NULL) {
        return GEMINI_PART_FUNCTION_CALL;
    }
    if (wire_map(wire_member(part, "functionResponse")) != NULL) {
        return GEMINI_PART_FUNCTION_RESPONSE;
    }
    if (wire_map(wire_member(part, "inlineData")) != NULL) {
        return GEMINI_PART_INLINE_DATA;
    }
    if (wire_map(wire_member(part, "fileData")) != NULL) {
        return GEMINI_PART_FILE_DATA;
    }
    if (cJSON_IsTrue(wire_member(part, "thought"))) {
        return GEMINI_PART_THOUGHT;
    }
    return wire_string(wire_member(part, "text")) != NULL ? GEMINI_PART_TEXT : GEMINI_PART_OTHER;
}

/** The members of `wire` not among `read`, as a record; NULL for none. */
static const spisor_value *unread_of(wire_reader *reader, const cJSON *wire, const char *const *read,
                                     size_t read_count) {
    return wire_record_of_unconsumed(reader, wire, read, read_count);
}

const spisor_value *gemini_part_extra(wire_reader *reader, const cJSON *part, gemini_part_kind kind) {
    switch (kind) {
    case GEMINI_PART_FUNCTION_CALL:
        return unread_of(reader, part, WIRE_KEYS_OF(FUNCTION_CALL_PART));
    case GEMINI_PART_FUNCTION_RESPONSE:
        return unread_of(reader, part, WIRE_KEYS_OF(FUNCTION_RESPONSE_PART));
    case GEMINI_PART_INLINE_DATA:
        return unread_of(reader, part, WIRE_KEYS_OF(INLINE_DATA_PART));
    case GEMINI_PART_FILE_DATA:
        return unread_of(reader, part, WIRE_KEYS_OF(FILE_DATA_PART));
    case GEMINI_PART_THOUGHT:
        return unread_of(reader, part, WIRE_KEYS_OF(THOUGHT_PART));
    case GEMINI_PART_TEXT:
        return unread_of(reader, part, WIRE_KEYS_OF(TEXT_PART));
    default:
        return NULL;
    }
}

static void put_record(wire_reader *reader, wire_extension_list *extensions, const char *key,
                       const spisor_value *record) {
    if (record != NULL) {
        wire_extensions_put_value(reader, extensions, key, record);
    }
}

void gemini_ordinals_begin(wire_reader *reader, gemini_ordinals *ordinals, size_t capacity) {
    memset(ordinals, 0, sizeof *ordinals);
    ordinals->names = wire_take(reader, capacity, sizeof *ordinals->names);
    ordinals->calls = wire_take(reader, capacity, sizeof *ordinals->calls);
    ordinals->responses = wire_take(reader, capacity, sizeof *ordinals->responses);
    if (ordinals->names != NULL && ordinals->calls != NULL && ordinals->responses != NULL) {
        ordinals->capacity = capacity;
    }
}

size_t gemini_part_total(const cJSON *contents) {
    size_t total = 0;
    const cJSON *content = NULL;
    cJSON_ArrayForEach(content, contents) {
        total += (size_t)cJSON_GetArraySize(wire_list(wire_member(content, "parts")));
    }
    return total;
}

/** The counter of `name` among the calls or the responses, a new one at 0 on its first sight; NULL without room. */
static uint64_t *ordinal_counter(gemini_ordinals *ordinals, const char *name, int is_call) {
    if (ordinals == NULL) {
        return NULL;
    }
    size_t at = 0;
    while (at < ordinals->count && strcmp(ordinals->names[at], name) != 0) {
        at++;
    }
    if (at == ordinals->count) {
        if (ordinals->count == ordinals->capacity) {
            return NULL;
        }
        ordinals->names[ordinals->count++] = name;
    }
    return is_call ? &ordinals->calls[at] : &ordinals->responses[at];
}

/** The id `<name>#<ordinal>` of the next call or response of `name` that has none, in the reader's storage. */
static const char *id_from_name(wire_reader *reader, gemini_ordinals *ordinals, const char *name, int is_call) {
    uint64_t *counter = ordinal_counter(ordinals, name, is_call);
    uint64_t ordinal = counter == NULL ? 1 : ++*counter;
    char suffix[24];
    size_t suffix_length = 0;
    do {
        suffix[sizeof suffix - 1 - suffix_length++] = (char)('0' + ordinal % 10);
        ordinal /= 10;
    } while (ordinal > 0);
    size_t name_length = strlen(name);
    char *id = wire_take(reader, name_length + suffix_length + 2, 1);
    if (id != NULL) {
        memcpy(id, name, name_length);
        id[name_length] = '#';
        memcpy(id + name_length + 1, suffix + sizeof suffix - suffix_length, suffix_length);
    }
    return id;
}

static void decode_function_call(wire_reader *reader, const cJSON *call, gemini_ordinals *ordinals,
                                 forebay_ir_block *block, wire_extension_list *extensions) {
    const char *id = wire_string(wire_member(call, "id"));
    const char *name = wire_string_or_empty(wire_member(call, "name"));
    const cJSON *args = wire_member(call, "args");
    block->kind = FOREBAY_IR_BLOCK_TOOL_USE;
    block->name = wire_copy_text(reader, name);
    block->id = id != NULL ? wire_copy_text(reader, id) : id_from_name(reader, ordinals, name, 1);
    if (id == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_ID_FROM_NAME);
    }
    if (args == NULL || cJSON_IsNull(args)) {
        block->input = wire_null_value();
        wire_extensions_put_flag(reader, extensions,
                                 args == NULL ? GEMINI_EXTENSION_ARGS_IS_ABSENT : GEMINI_EXTENSION_ARGS_IS_NULL);
    } else {
        block->input = wire_copy_value(reader, args);
    }
}

/** Whether a response is `{"result": text}`, an `isError` boolean beside it allowed, and nothing else. */
static int is_result_shape(const cJSON *response) {
    if (wire_string(wire_member(response, "result")) == NULL) {
        return 0;
    }
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, response) {
        int is_error_flag = strcmp(member->string, "isError") == 0 && cJSON_IsBool(member);
        if (strcmp(member->string, "result") != 0 && !is_error_flag) {
            return 0;
        }
    }
    return 1;
}

/** A tool result's content: the text of a result shape, else the response written as JSON, kept in $responseRaw. */
static void decode_response_content(wire_reader *reader, const cJSON *response, forebay_ir_block *block,
                                    wire_extension_list *extensions) {
    if (response == NULL) {
        wire_wrap_text(reader, "", &block->content, &block->content_count);
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_RESPONSE_IS_ABSENT);
        return;
    }
    if (is_result_shape(response)) {
        wire_wrap_text(reader, wire_string(wire_member(response, "result")), &block->content, &block->content_count);
        block->has_is_error = (uint32_t)wire_boolean(wire_member(response, "isError"), &block->is_error);
        return;
    }
    char *text = spisor_json_stringify(response);
    if (text == NULL) {
        reader->out_of_memory = 1;
        return;
    }
    wire_wrap_text(reader, text, &block->content, &block->content_count);
    spisor_memory_release(text);
    wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_RESPONSE_RAW, response);
}

/**
 * A function response: its id, or one from its name and ordinal noted `$idFromName`; a name its tool use does not give
 * in `$nameRaw`.
 */
static void decode_function_response(wire_reader *reader, const cJSON *response_part,
                                     const gemini_tool_names *names, gemini_ordinals *ordinals,
                                     forebay_ir_block *block, wire_extension_list *extensions) {
    const char *id = wire_string(wire_member(response_part, "id"));
    const char *name = wire_string(wire_member(response_part, "name"));
    block->kind = FOREBAY_IR_BLOCK_TOOL_RESULT;
    if (id == NULL) {
        block->tool_use_id = id_from_name(reader, ordinals, name == NULL ? "" : name, 0);
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_ID_FROM_NAME);
    } else {
        const char *paired = gemini_tool_name_of(names, id);
        block->tool_use_id = wire_copy_text(reader, id);
        if (name != NULL && (paired == NULL || strcmp(paired, name) != 0)) {
            wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_NAME_RAW, wire_member(response_part, "name"));
        }
    }
    decode_response_content(reader, wire_member(response_part, "response"), block, extensions);
}

static void decode_image(wire_reader *reader, const cJSON *data, const char *location, forebay_ir_block *block,
                         wire_extension_list *extensions) {
    block->kind = FOREBAY_IR_BLOCK_IMAGE;
    block->media_type = wire_copy_text(reader, wire_string_or_empty(wire_member(data, "mimeType")));
    if (wire_member(data, "mimeType") == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_MIME_TYPE_IS_ABSENT);
    }
    const char *where = wire_string(wire_member(data, location));
    if (strcmp(location, "fileUri") == 0) {
        block->url = wire_copy_text(reader, where);
    } else {
        block->data = wire_copy_text(reader, where);
    }
}

static void decode_thought(wire_reader *reader, const cJSON *part, forebay_ir_block *block,
                           wire_extension_list *extensions) {
    const char *text = wire_string(wire_member(part, "text"));
    block->kind = FOREBAY_IR_BLOCK_THINKING;
    block->text = wire_copy_text(reader, text == NULL ? "" : text);
    block->signature = wire_copy_text(reader, wire_string(wire_member(part, "thoughtSignature")));
    if (text == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_TEXT_IS_ABSENT);
    }
}

/** The inner object a part kind holds and the members a block reads of it; NULL for a kind with none. */
static const cJSON *inner_of(const cJSON *part, gemini_part_kind kind, const char *const **read, size_t *count) {
    switch (kind) {
    case GEMINI_PART_FUNCTION_CALL:
        *read = FUNCTION_CALL_READ;
        *count = sizeof FUNCTION_CALL_READ / sizeof FUNCTION_CALL_READ[0];
        return wire_member(part, "functionCall");
    case GEMINI_PART_FUNCTION_RESPONSE:
        *read = FUNCTION_RESPONSE_READ;
        *count = sizeof FUNCTION_RESPONSE_READ / sizeof FUNCTION_RESPONSE_READ[0];
        return wire_member(part, "functionResponse");
    case GEMINI_PART_INLINE_DATA:
        *read = INLINE_DATA_READ;
        *count = sizeof INLINE_DATA_READ / sizeof INLINE_DATA_READ[0];
        return wire_member(part, "inlineData");
    case GEMINI_PART_FILE_DATA:
        *read = FILE_DATA_READ;
        *count = sizeof FILE_DATA_READ / sizeof FILE_DATA_READ[0];
        return wire_member(part, "fileData");
    default:
        return NULL;
    }
}

void gemini_decode_part(wire_reader *reader, const cJSON *part, const gemini_tool_names *names,
                        gemini_ordinals *ordinals, forebay_ir_block *block) {
    gemini_part_kind kind = gemini_part_kind_of(part);
    if (kind == GEMINI_PART_OTHER) {
        block->kind = FOREBAY_IR_BLOCK_UNKNOWN;
        block->raw = wire_copy_value(reader, part);
        return;
    }
    const char *const *read = NULL;
    size_t read_count = 0;
    const cJSON *inner = inner_of(part, kind, &read, &read_count);
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, BLOCK_TRANSLATOR_KEYS, 0);
    if (kind == GEMINI_PART_FUNCTION_CALL) {
        decode_function_call(reader, inner, ordinals, block, &extensions);
    } else if (kind == GEMINI_PART_FUNCTION_RESPONSE) {
        decode_function_response(reader, inner, names, ordinals, block, &extensions);
    } else if (kind == GEMINI_PART_INLINE_DATA || kind == GEMINI_PART_FILE_DATA) {
        decode_image(reader, inner, kind == GEMINI_PART_FILE_DATA ? "fileUri" : "data", block, &extensions);
    } else if (kind == GEMINI_PART_THOUGHT) {
        decode_thought(reader, part, block, &extensions);
    } else {
        block->kind = FOREBAY_IR_BLOCK_TEXT;
        block->text = wire_copy_text(reader, wire_string(wire_member(part, "text")));
    }
    put_record(reader, &extensions, GEMINI_EXTENSION_PART_EXTRA_RAW, gemini_part_extra(reader, part, kind));
    if (inner != NULL) {
        put_record(reader, &extensions, GEMINI_EXTENSION_INNER_EXTRA_RAW, unread_of(reader, inner, read, read_count));
    }
    block->extensions = wire_extensions_finish(reader, &extensions);
}

int gemini_decode_parts(wire_reader *reader, const cJSON *parts, const gemini_tool_names *names,
                        gemini_ordinals *ordinals, const forebay_ir_block **blocks, size_t *count) {
    *blocks = NULL;
    *count = 0;
    if (wire_list(parts) == NULL) {
        return 0;
    }
    size_t size = wire_map_count(parts);
    forebay_ir_block *decoded = wire_take(reader, size, sizeof *decoded);
    if (size > 0 && decoded == NULL) {
        return 1;
    }
    const cJSON *part = NULL;
    for (size_t index = 0; index < size; index++) {
        part = wire_next_map(parts, part);
        gemini_decode_part(reader, part, names, ordinals, &decoded[index]);
    }
    *blocks = decoded;
    *count = size;
    return 1;
}

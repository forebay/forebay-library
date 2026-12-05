#include <string.h>

#include "gemini_codec.h"
#include "stop_reason_map.h"
#include "wire_read.h"

/**
 * $responseIdIsAbsent, $modelVersionIsAbsent, $candidatesIsAbsent, $candidatesExtra, $contentIsAbsent or else
 * $contentExtra, $partsIsAbsent and $roleIsAbsent, $finishReasonRaw or its absence, $candidateIndexRaw or its absence
 * and $candidateExtra.
 */
#define RESPONSE_TRANSLATOR_KEYS 10

static const char *const RESPONSE_READ[] = {"candidates", "usageMetadata", "modelVersion", "responseId"};
static const char *const CANDIDATE_READ[] = {"content", "finishReason", "index"};
static const char *const MODEL_CONTENT_READ[] = {"role", "parts"};
static const char *const CONTENT_READ[] = {"parts"};

static const spisor_value *unread_of(wire_reader *reader, const cJSON *wire, const char *const *read,
                                     size_t read_count) {
    wire_extension_list unread;
    wire_extensions_begin(reader, &unread, 0, (size_t)cJSON_GetArraySize(wire));
    wire_extensions_put_unconsumed(reader, &unread, wire, read, read_count);
    return wire_extensions_finish(reader, &unread);
}

static void put_record(wire_reader *reader, wire_extension_list *extensions, const char *key,
                       const spisor_value *record) {
    if (record != NULL) {
        wire_extensions_put_value(reader, extensions, key, record);
    }
}

/** A text member as the IR's required text, "" for an absent one, which `absent_key` then notes. */
static const char *required_text(wire_reader *reader, const cJSON *root, const char *member, const char *absent_key,
                                 wire_extension_list *extensions) {
    const char *text = wire_string(wire_member(root, member));
    if (text == NULL) {
        wire_extensions_put_flag(reader, extensions, absent_key);
    }
    return wire_copy_text(reader, text == NULL ? "" : text);
}

static int has_tool_use(const forebay_ir_response *response) {
    for (size_t index = 0; index < response->content_count; index++) {
        if (response->content[index].kind == FOREBAY_IR_BLOCK_TOOL_USE) {
            return 1;
        }
    }
    return 0;
}

/** The content's parts; a role other than `model` and every other member kept in $contentExtra. */
static void decode_content(wire_reader *reader, const cJSON *content, forebay_ir_response *response,
                           wire_extension_list *extensions) {
    if (content == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_CONTENT_IS_ABSENT);
        return;
    }
    const cJSON *parts = wire_member(content, "parts");
    gemini_decode_parts(reader, parts, NULL, &response->content, &response->content_count);
    if (parts == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_PARTS_IS_ABSENT);
    }
    const char *role = wire_string(wire_member(content, "role"));
    int is_model = role != NULL && strcmp(role, "model") == 0;
    put_record(reader, extensions, GEMINI_EXTENSION_CONTENT_EXTRA,
               is_model ? unread_of(reader, content, WIRE_KEYS_OF(MODEL_CONTENT_READ))
                        : unread_of(reader, content, WIRE_KEYS_OF(CONTENT_READ)));
    if (wire_member(content, "role") == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_ROLE_IS_ABSENT);
    }
}

static void decode_finish_reason(wire_reader *reader, const cJSON *candidate, forebay_ir_response *response,
                                 wire_extension_list *extensions) {
    const cJSON *finish_reason = wire_member(candidate, "finishReason");
    if (finish_reason == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_FINISH_REASON_IS_ABSENT);
    } else {
        wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_FINISH_REASON_RAW, finish_reason);
    }
    response->stop_reason =
        has_tool_use(response) ? "tool_use" : gemini_stop_reason_to_ir(wire_string(finish_reason));
}

/** A candidate index: absent noted, 0 written by default, any other kept. */
static void decode_index(wire_reader *reader, const cJSON *candidate, wire_extension_list *extensions) {
    const cJSON *index = wire_member(candidate, "index");
    if (index == NULL) {
        wire_extensions_put_flag(reader, extensions, GEMINI_EXTENSION_CANDIDATE_INDEX_IS_ABSENT);
    } else if (!cJSON_IsNumber(index) || index->valuedouble != 0) {
        wire_extensions_put_json(reader, extensions, GEMINI_EXTENSION_CANDIDATE_INDEX_RAW, index);
    }
}

static void decode_candidate(wire_reader *reader, const cJSON *candidate, forebay_ir_response *response,
                             wire_extension_list *extensions) {
    decode_content(reader, wire_map(wire_member(candidate, "content")), response, extensions);
    decode_finish_reason(reader, candidate, response, extensions);
    decode_index(reader, candidate, extensions);
    put_record(reader, extensions, GEMINI_EXTENSION_CANDIDATE_EXTRA,
               unread_of(reader, candidate, WIRE_KEYS_OF(CANDIDATE_READ)));
}

/** Every candidate after the first, kept whole as a list; nothing for one candidate or none. */
static void put_extra_candidates(wire_reader *reader, const cJSON *candidates, wire_extension_list *extensions) {
    if (cJSON_GetArraySize(candidates) < 2) {
        return;
    }
    const spisor_value *all = wire_copy_value(reader, candidates);
    if (all == NULL || all->kind != SPISOR_VALUE_LIST) {
        return;
    }
    spisor_value rest = *all;
    rest.items = all->items + 1;
    rest.count = all->count - 1;
    wire_extensions_put_value(reader, extensions, GEMINI_EXTENSION_CANDIDATES_EXTRA, &rest);
}

static void decode_members(body_reading *reading, const cJSON *root, forebay_ir_response *response) {
    wire_reader *reader = &reading->reader;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, RESPONSE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    response->id = required_text(reader, root, "responseId", GEMINI_EXTENSION_RESPONSE_ID_IS_ABSENT, &extensions);
    response->model =
        required_text(reader, root, "modelVersion", GEMINI_EXTENSION_MODEL_VERSION_IS_ABSENT, &extensions);
    const cJSON *candidates = wire_member(root, "candidates");
    const cJSON *first = wire_map(cJSON_GetArrayItem(wire_list(candidates), 0));
    if (candidates == NULL) {
        wire_extensions_put_flag(reader, &extensions, GEMINI_EXTENSION_CANDIDATES_IS_ABSENT);
    }
    if (first != NULL) {
        decode_candidate(reader, first, response, &extensions);
    }
    put_extra_candidates(reader, wire_list(candidates), &extensions);
    response->usage = gemini_decode_usage(reader, wire_member(root, "usageMetadata"), &reading->refused);
    wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(RESPONSE_READ));
    response->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_response *gemini_decode_response(body_reading *reading, const cJSON *root) {
    forebay_ir_response *response = wire_take(&reading->reader, 1, sizeof *response);
    if (response == NULL) {
        return NULL;
    }
    response->size = (uint32_t)sizeof *response;
    response->id = "";
    response->model = "";
    response->stop_reason = STOP_REASON_UNMAPPED;
    if (wire_map(root) != NULL) {
        decode_members(reading, root, response);
    }
    return reading->reader.out_of_memory ? NULL : response;
}

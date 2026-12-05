#include "gemini_codec.h"

static const spisor_value *recorded(const forebay_ir_response *response, const char *key) {
    return wire_extension_of(response->extensions, key);
}

static int is_noted(const forebay_ir_response *response, const char *key) {
    return wire_extension_flag_is_set(response->extensions, key);
}

/** Sets a member to the text unless the body had none and the text is still the "" read in its place. */
static void set_unless_absent(wire_writer *writer, cJSON *wire, const char *member, const char *text,
                              const forebay_ir_response *response, const char *absent_key) {
    if (text[0] != '\0' || !is_noted(response, absent_key)) {
        wire_set_text(writer, wire, member, text);
    }
}

static cJSON *encode_content(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *content = wire_new_object(writer);
    if (!is_noted(response, GEMINI_EXTENSION_ROLE_IS_ABSENT)) {
        wire_set_text(writer, content, "role", "model");
    }
    if (response->content_count > 0 || !is_noted(response, GEMINI_EXTENSION_PARTS_IS_ABSENT)) {
        wire_set(writer, content, "parts",
                 gemini_encode_parts(writer, response->content, response->content_count, NULL));
    }
    wire_set_record(writer, content, recorded(response, GEMINI_EXTENSION_CONTENT_EXTRA),
                    GEMINI_EXTENSION_CONTENT_EXTRA);
    return content;
}

static cJSON *encode_first_candidate(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *candidate = wire_new_object(writer);
    if (response->content_count > 0 || !is_noted(response, GEMINI_EXTENSION_CONTENT_IS_ABSENT)) {
        wire_set(writer, candidate, "content", encode_content(writer, response));
    }
    const spisor_value *finish_reason = recorded(response, GEMINI_EXTENSION_FINISH_REASON_RAW);
    if (finish_reason != NULL) {
        wire_set_value(writer, candidate, "finishReason", finish_reason, GEMINI_EXTENSION_FINISH_REASON_RAW);
    } else if (!is_noted(response, GEMINI_EXTENSION_FINISH_REASON_IS_ABSENT)) {
        wire_set_text(writer, candidate, "finishReason", gemini_stop_reason_to_wire(response->stop_reason));
    }
    const spisor_value *index = recorded(response, GEMINI_EXTENSION_CANDIDATE_INDEX_RAW);
    if (index != NULL) {
        wire_set_value(writer, candidate, "index", index, GEMINI_EXTENSION_CANDIDATE_INDEX_RAW);
    } else if (!is_noted(response, GEMINI_EXTENSION_CANDIDATE_INDEX_IS_ABSENT)) {
        wire_set_count(writer, candidate, "index", 0);
    }
    wire_set_record(writer, candidate, recorded(response, GEMINI_EXTENSION_CANDIDATE_EXTRA),
                    GEMINI_EXTENSION_CANDIDATE_EXTRA);
    return candidate;
}

static void set_candidates(wire_writer *writer, cJSON *wire, const forebay_ir_response *response) {
    if (response->content_count == 0 && is_noted(response, GEMINI_EXTENSION_CANDIDATES_IS_ABSENT)) {
        return;
    }
    cJSON *candidates = wire_new_array(writer);
    wire_append(writer, candidates, encode_first_candidate(writer, response));
    const spisor_value *extra =
        wire_value_of_kind(recorded(response, GEMINI_EXTENSION_CANDIDATES_EXTRA), SPISOR_VALUE_LIST);
    for (size_t index = 0; extra != NULL && index < extra->count; index++) {
        wire_append(writer, candidates,
                    wire_json_of(writer, &extra->items[index], GEMINI_EXTENSION_CANDIDATES_EXTRA));
    }
    wire_set(writer, wire, "candidates", candidates);
}

cJSON *gemini_encode_response_object(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *wire = wire_new_object(writer);
    set_unless_absent(writer, wire, "responseId", response->id, response, GEMINI_EXTENSION_RESPONSE_ID_IS_ABSENT);
    set_candidates(writer, wire, response);
    if (response->usage != NULL) {
        wire_set(writer, wire, "usageMetadata", gemini_encode_usage(writer, response->usage));
    }
    set_unless_absent(writer, wire, "modelVersion", response->model, response,
                      GEMINI_EXTENSION_MODEL_VERSION_IS_ABSENT);
    wire_set_extensions(writer, wire, response->extensions, GEMINI_EXTENSION_EXTRA);
    return wire;
}

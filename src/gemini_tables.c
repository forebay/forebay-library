#include <string.h>

#include "gemini_codec.h"
#include "stop_reason_map.h"
#include "usage_map.h"

static const stop_reason_pair GEMINI_FINISH_REASONS[] = {
    {"STOP", "end_turn"},
    {"MAX_TOKENS", "max_tokens"},
};

static const stop_reason_map GEMINI_STOP_REASONS = {
    GEMINI_FINISH_REASONS, sizeof GEMINI_FINISH_REASONS / sizeof GEMINI_FINISH_REASONS[0], "STOP"};

static const usage_field GEMINI_USAGE_FIELDS[] = {
    USAGE_FIELD(NULL, "promptTokenCount", input_tokens),
    USAGE_FIELD(NULL, "candidatesTokenCount", output_tokens),
    USAGE_FIELD(NULL, "cachedContentTokenCount", cache_read_input_tokens),
    USAGE_FIELD(NULL, "thoughtsTokenCount", reasoning_tokens),
    USAGE_FIELD(NULL, "totalTokenCount", total_tokens),
};

static const usage_map GEMINI_USAGE = {GEMINI_USAGE_FIELDS, sizeof GEMINI_USAGE_FIELDS / sizeof GEMINI_USAGE_FIELDS[0],
                                       1, 1, GEMINI_EXTENSION_EXTRA};

static const wire_refusal_reason CACHED_PAST_PROMPT = {
    "a usageMetadata's cachedContentTokenCount is more than its promptTokenCount, which counts them",
    "send cachedContentTokenCount no larger than promptTokenCount"};

const char *gemini_stop_reason_to_ir(const char *finish_reason) {
    return stop_reason_to_ir(&GEMINI_STOP_REASONS, finish_reason);
}

const char *gemini_stop_reason_to_wire(const char *stop_reason) {
    return stop_reason_to_wire(&GEMINI_STOP_REASONS, stop_reason);
}

const forebay_ir_usage *gemini_decode_usage(wire_reader *reader, const cJSON *wire,
                                            const wire_refusal_reason **refused) {
    int cache_reads_past_input = 0;
    const forebay_ir_usage *usage = usage_decode(reader, &GEMINI_USAGE, wire, &cache_reads_past_input);
    if (cache_reads_past_input) {
        *refused = &CACHED_PAST_PROMPT;
    }
    return usage;
}

cJSON *gemini_encode_usage(wire_writer *writer, const forebay_ir_usage *usage) {
    return usage_encode(writer, &GEMINI_USAGE, usage);
}

/** The position of the tool use whose id is `id`, `count` for none. */
static size_t tool_position(const gemini_tool_names *names, const char *id) {
    for (size_t index = 0; names != NULL && id != NULL && index < names->count; index++) {
        if (names->ids[index] != NULL && strcmp(names->ids[index], id) == 0) {
            return index;
        }
    }
    return names == NULL ? 0 : names->count;
}

const char *gemini_tool_name_of(const gemini_tool_names *names, const char *id) {
    size_t position = tool_position(names, id);
    return names == NULL || position == names->count ? NULL : names->names[position];
}

int gemini_tool_id_is_from_name(const gemini_tool_names *names, const char *id) {
    size_t position = tool_position(names, id);
    return names != NULL && position < names->count && names->from_name != NULL && names->from_name[position];
}

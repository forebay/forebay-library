#include <string.h>

#include "responses_codec.h"
#include "stop_reason_map.h"
#include "usage_map.h"
#include "wire_read.h"

static const usage_field RESPONSES_USAGE_FIELDS[] = {
    USAGE_FIELD(NULL, "input_tokens", input_tokens),
    USAGE_FIELD(NULL, "output_tokens", output_tokens),
    USAGE_FIELD(NULL, "total_tokens", total_tokens),
    USAGE_FIELD("input_tokens_details", "cached_tokens", cache_read_input_tokens),
    USAGE_FIELD("input_tokens_details", "cache_write_tokens", cache_creation_input_tokens),
    USAGE_FIELD("output_tokens_details", "reasoning_tokens", reasoning_tokens),
};

static const usage_map RESPONSES_USAGE = {
    RESPONSES_USAGE_FIELDS, sizeof RESPONSES_USAGE_FIELDS / sizeof RESPONSES_USAGE_FIELDS[0], 0, 1, NULL};

static const wire_refusal_reason CACHED_PAST_INPUT = {
    "a usage's cached_tokens and cache_write_tokens are more than its input_tokens, which count them",
    "send cached_tokens and cache_write_tokens no larger than input_tokens together"};

static const wire_refusal_reason UNREADABLE_ARGUMENTS = {
    "a function_call's arguments are neither empty nor JSON this library can read, so its input cannot be read",
    "send each function_call's arguments as JSON text without a NUL in any string"};

const wire_refusal_reason *responses_unreadable_arguments(void) {
    return &UNREADABLE_ARGUMENTS;
}

const forebay_ir_usage *responses_decode_usage(wire_reader *reader, const cJSON *wire,
                                               const wire_refusal_reason **refused) {
    int cached_past_input = 0;
    const forebay_ir_usage *usage = usage_decode(reader, &RESPONSES_USAGE, wire, &cached_past_input);
    if (cached_past_input) {
        *refused = &CACHED_PAST_INPUT;
    }
    return usage;
}

const char *responses_stop_reason_of(const cJSON *response, int calls_a_tool) {
    const char *status = wire_string(wire_member(response, "status"));
    const char *reason = wire_string(wire_member(wire_map(wire_member(response, "incomplete_details")), "reason"));
    if (status == NULL || strcmp(status, "completed") == 0) {
        return calls_a_tool ? "tool_use" : "end_turn";
    }
    if (strcmp(status, "incomplete") != 0 || reason == NULL) {
        return STOP_REASON_UNMAPPED;
    }
    if (strcmp(reason, "max_output_tokens") == 0) {
        return "max_tokens";
    }
    return strcmp(reason, "content_filter") == 0 ? "refusal" : STOP_REASON_UNMAPPED;
}

int responses_is_type(const cJSON *item, const char *type) {
    const char *held = wire_string(wire_member(item, "type"));
    return held != NULL && strcmp(held, type) == 0;
}

const char *responses_part_text(const cJSON *part) {
    if (responses_is_type(part, "output_text")) {
        return wire_string(wire_member(part, "text"));
    }
    return responses_is_type(part, "refusal") ? wire_string(wire_member(part, "refusal")) : NULL;
}

/** Joins the texts of the parts; "" for none, NULL once memory has run out. */
static const char *joined_texts(wire_reader *reader, const cJSON *parts) {
    size_t length = 0;
    const cJSON *part = NULL;
    cJSON_ArrayForEach(part, parts) {
        const char *text = wire_string(wire_member(part, "text"));
        length += text == NULL ? 0 : strlen(text) + strlen(RESPONSES_TEXT_BREAK);
    }
    char *joined = wire_take(reader, length + 1, 1);
    size_t at = 0;
    cJSON_ArrayForEach(part, parts) {
        const char *text = wire_string(wire_member(part, "text"));
        if (joined == NULL || text == NULL) {
            continue;
        }
        if (at > 0) {
            memcpy(joined + at, RESPONSES_TEXT_BREAK, strlen(RESPONSES_TEXT_BREAK));
            at += strlen(RESPONSES_TEXT_BREAK);
        }
        memcpy(joined + at, text, strlen(text));
        at += strlen(text);
    }
    return joined;
}

const char *responses_reasoning_text(wire_reader *reader, const cJSON *item) {
    const cJSON *summary = wire_list(wire_member(item, "summary"));
    return joined_texts(reader, cJSON_GetArraySize(summary) > 0 ? summary : wire_list(wire_member(item, "content")));
}

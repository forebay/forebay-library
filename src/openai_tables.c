#include <string.h>

#include "openai_codec.h"
#include "stop_reason_map.h"
#include "usage_map.h"

static const stop_reason_pair OPENAI_FINISH_REASONS[] = {
    {"stop", "end_turn"},
    {"length", "max_tokens"},
    {"tool_calls", "tool_use"},
};

static const stop_reason_map OPENAI_STOP_REASONS = {
    OPENAI_FINISH_REASONS, sizeof OPENAI_FINISH_REASONS / sizeof OPENAI_FINISH_REASONS[0], "stop"};

static const usage_field OPENAI_USAGE_FIELDS[] = {
    USAGE_FIELD(NULL, "prompt_tokens", input_tokens),
    USAGE_FIELD(NULL, "completion_tokens", output_tokens),
    USAGE_FIELD(NULL, "total_tokens", total_tokens),
    USAGE_FIELD("prompt_tokens_details", "cached_tokens", cache_read_input_tokens),
    USAGE_FIELD("completion_tokens_details", "reasoning_tokens", reasoning_tokens),
};

static const usage_map OPENAI_USAGE = {OPENAI_USAGE_FIELDS, sizeof OPENAI_USAGE_FIELDS / sizeof OPENAI_USAGE_FIELDS[0],
                                       1, 1, OPENAI_EXTENSION_EXTRA};

static const wire_refusal_reason UNREADABLE_ARGUMENTS = {
    "a tool call's function.arguments is neither empty nor JSON this library can read, so its input cannot be read",
    "send each tool call's arguments as JSON text without a NUL in any string"};

static const wire_refusal_reason CACHED_PAST_PROMPT = {
    "a usage's prompt_tokens_details.cached_tokens is more than its prompt_tokens, which count them",
    "send cached_tokens no larger than prompt_tokens"};

const wire_refusal_reason *openai_unreadable_arguments(void) {
    return &UNREADABLE_ARGUMENTS;
}

const wire_refusal_reason *openai_cached_past_prompt(void) {
    return &CACHED_PAST_PROMPT;
}

const char *openai_stop_reason_to_ir(const char *finish_reason) {
    return stop_reason_to_ir(&OPENAI_STOP_REASONS, finish_reason);
}

const char *openai_stop_reason_to_wire(const char *stop_reason) {
    return stop_reason_to_wire(&OPENAI_STOP_REASONS, stop_reason);
}

const forebay_ir_usage *openai_decode_usage(wire_reader *reader, const cJSON *wire,
                                            const wire_refusal_reason **refused) {
    int cache_reads_past_input = 0;
    const forebay_ir_usage *usage = usage_decode(reader, &OPENAI_USAGE, wire, &cache_reads_past_input);
    if (cache_reads_past_input) {
        *refused = &CACHED_PAST_PROMPT;
    }
    return usage;
}

cJSON *openai_encode_usage(wire_writer *writer, const forebay_ir_usage *usage) {
    return usage_encode(writer, &OPENAI_USAGE, usage);
}

int openai_is_cut_for(const char *finish_reason) {
    return finish_reason != NULL &&
           (strcmp(finish_reason, "length") == 0 || strcmp(finish_reason, "content_filter") == 0);
}

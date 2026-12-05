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
                                       1};

static const openai_refusal UNREADABLE_ARGUMENTS = {
    "a tool call's function.arguments is neither empty nor JSON this library can read, so its input cannot be read",
    "send each tool call's arguments as JSON text without a NUL in any string"};

static const openai_refusal CACHED_PAST_PROMPT = {
    "a usage's prompt_tokens_details.cached_tokens is more than its prompt_tokens, which count them",
    "send cached_tokens no larger than prompt_tokens"};

const openai_refusal *openai_unreadable_arguments(void) {
    return &UNREADABLE_ARGUMENTS;
}

const openai_refusal *openai_cached_past_prompt(void) {
    return &CACHED_PAST_PROMPT;
}

const char *openai_stop_reason_to_ir(const char *finish_reason) {
    return stop_reason_to_ir(&OPENAI_STOP_REASONS, finish_reason);
}

const char *openai_stop_reason_to_wire(const char *stop_reason) {
    return stop_reason_to_wire(&OPENAI_STOP_REASONS, stop_reason);
}

const forebay_ir_usage *openai_decode_usage(wire_reader *reader, const cJSON *wire, const openai_refusal **refused) {
    forebay_ir_usage *usage = usage_decode(reader, &OPENAI_USAGE, wire);
    if (usage == NULL || !usage->has_input_tokens || !usage->has_cache_read_input_tokens) {
        return usage;
    }
    if (usage->cache_read_input_tokens > usage->input_tokens) {
        *refused = &CACHED_PAST_PROMPT;
    } else {
        usage->input_tokens -= usage->cache_read_input_tokens;
    }
    return usage;
}

cJSON *openai_encode_usage(wire_writer *writer, const forebay_ir_usage *usage) {
    forebay_ir_usage prompt = *usage;
    if (prompt.has_input_tokens && prompt.has_cache_read_input_tokens) {
        prompt.input_tokens += prompt.cache_read_input_tokens;
    }
    return usage_encode(writer, &OPENAI_USAGE, &prompt);
}

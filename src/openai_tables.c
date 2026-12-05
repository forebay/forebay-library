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

static const usage_map OPENAI_USAGE = {OPENAI_USAGE_FIELDS, sizeof OPENAI_USAGE_FIELDS / sizeof OPENAI_USAGE_FIELDS[0]};

const char *openai_stop_reason_to_ir(const char *finish_reason) {
    return stop_reason_to_ir(&OPENAI_STOP_REASONS, finish_reason);
}

const char *openai_stop_reason_to_wire(const char *stop_reason) {
    return stop_reason_to_wire(&OPENAI_STOP_REASONS, stop_reason);
}

const forebay_ir_usage *openai_decode_usage(wire_reader *reader, const cJSON *wire) {
    return usage_decode(reader, &OPENAI_USAGE, wire);
}

cJSON *openai_encode_usage(wire_writer *writer, const forebay_ir_usage *usage) {
    return usage_encode(writer, &OPENAI_USAGE, usage);
}

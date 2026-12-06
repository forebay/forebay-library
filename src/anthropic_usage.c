#include "anthropic_decode.h"
#include "anthropic_encode.h"
#include "usage_map.h"

static const usage_field ANTHROPIC_USAGE_FIELDS[] = {
    USAGE_FIELD(NULL, "input_tokens", input_tokens),
    USAGE_FIELD(NULL, "output_tokens", output_tokens),
    USAGE_FIELD(NULL, "cache_creation_input_tokens", cache_creation_input_tokens),
    USAGE_FIELD(NULL, "cache_read_input_tokens", cache_read_input_tokens),
};

static const usage_map ANTHROPIC_USAGE = {ANTHROPIC_USAGE_FIELDS,
                                          sizeof ANTHROPIC_USAGE_FIELDS / sizeof ANTHROPIC_USAGE_FIELDS[0], 0, 0,
                                          ANTHROPIC_EXTENSION_EXTRA};

const forebay_ir_usage *anthropic_decode_usage(wire_reader *reader, const cJSON *wire) {
    int cache_reads_past_input = 0;
    return usage_decode(reader, &ANTHROPIC_USAGE, wire, &cache_reads_past_input);
}

cJSON *anthropic_encode_usage(wire_writer *writer, const forebay_ir_usage *usage) {
    return usage_encode(writer, &ANTHROPIC_USAGE, usage);
}

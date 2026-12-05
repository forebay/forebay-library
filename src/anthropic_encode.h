#ifndef ANTHROPIC_ENCODE_H
#define ANTHROPIC_ENCODE_H

#include <stddef.h>

#include "anthropic_keys.h"
#include "wire_writer.h"
#include "cJSON.h"
#include "forebay/ir.h"

/** The wire object of an IR request that ir_check_request accepted; NULL once the writer has failed. */
cJSON *anthropic_encode_request_object(wire_writer *writer, const forebay_ir_request *request);

/** The wire array of IR blocks; an absent list is empty. NULL once the writer has failed. */
cJSON *anthropic_encode_block_list(wire_writer *writer, const forebay_ir_block *blocks, size_t count);

/** The wire object of an IR response that ir_check_response accepted; NULL once the writer has failed. */
cJSON *anthropic_encode_response_object(wire_writer *writer, const forebay_ir_response *response);

/**
 * The `data` object of an event's SSE frame, as the translator's stream encoder builds it, from an event that
 * ir_check_events accepted; the frame's name is its `type`. NULL once the writer has failed.
 */
cJSON *anthropic_encode_stream_event(wire_writer *writer, const forebay_ir_event *event);

/** The wire object of IR usage, holding the counts that are present. NULL once the writer has failed. */
cJSON *anthropic_encode_usage(wire_writer *writer, const forebay_ir_usage *usage);

/** Sets `key` to the blocks as a string when wire_is_written_as_string says so, else as the block list. */
void anthropic_set_content(wire_writer *writer, cJSON *object, const char *key, const spisor_value *extensions,
                           const char *string_flag, const forebay_ir_block *blocks, size_t count);

#endif

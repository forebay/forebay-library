#ifndef FOREBAY_TEST_ANTHROPIC_SHORT_H
#define FOREBAY_TEST_ANTHROPIC_SHORT_H

#include "forebay/anthropic.h"

/**
 * @file
 * The format's service and what its operations take and answer under short names, and the frames of its streams that tests expect.
 */

typedef forebay_anthropic_body_answer body_answer;
typedef forebay_anthropic_body_argument body_argument;
typedef forebay_anthropic_encode_response_argument response_argument;
typedef forebay_anthropic_own_body_answer own_body_answer;
typedef forebay_anthropic_prompt_models_answer models_answer;
typedef forebay_anthropic_request_answer request_answer;
typedef forebay_anthropic_stream_encode_argument encode_argument;
typedef forebay_anthropic_stream_encoder stream_encoder;

#define BLOCK_START "content_block_start"
#define BLOCK_DELTA "content_block_delta"
#define BLOCK_STOP "content_block_stop"
#define FRAME(type, members) "event: " type "\ndata: {\"type\":\"" type "\"," members "}\n\n"

static inline const forebay_anthropic_definition *format(void) {
    return (const forebay_anthropic_definition *)forebay_anthropic_definition_of();
}

#endif

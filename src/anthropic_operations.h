#ifndef ANTHROPIC_OPERATIONS_H
#define ANTHROPIC_OPERATIONS_H

#include "answer_storage.h"
#include "anthropic_reply_head.h"
#include "forebay/anthropic.h"
#include "ir_check.h"
#include "spisor/definition.h"
#include "wire_refusal.h"
#include "wire_writer.h"

/** The operations of the anthropic definition, and what they share: shapes, refusals and releases. */

#define ANTHROPIC_BODY_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_body_answer, storage)

/** The release of an answer held in a storage chain, doing nothing for NULL or an answer short of its shape. */
#define ANTHROPIC_RELEASE_ANSWER(name, type, shape)                    \
    void name(void *context, type *answer) {                           \
        (void)context;                                                 \
        if (answer != NULL && spisor_has_shape(answer->size, shape)) { \
            forebay_storage_release(answer->storage);                  \
            SPISOR_CLEAR_ANSWER(answer, shape);                        \
        }                                                              \
    }

/** The wire object of an Anthropic error, NULL once the writer has failed. */
cJSON *anthropic_error_object(wire_writer *writer, const char *error_type, const char *message);

/**
 * Fills the answer with the JSON of a wire object the writer built, which it deletes, or answers what the writer
 * failed with: MALFORMED with the refusal of the problem it found, or OUT_OF_MEMORY. The answer is left empty unless
 * OK.
 */
spisor_status anthropic_finish_body(const wire_writer *writer, cJSON *wire, forebay_anthropic_body_answer *answer,
                                    spisor_refusal *refusal);

/** anthropic_finish_body, then on OK the JSON reply of `status` the body goes out in. */
spisor_status anthropic_finish_reply(const wire_writer *writer, cJSON *wire, uint32_t status,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal);

spisor_status anthropic_stream_decoder_open(void *context, forebay_anthropic_stream_decoder **decoder,
                                            spisor_refusal *refusal);
spisor_status anthropic_stream_decode(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                      forebay_anthropic_events_answer *answer, spisor_refusal *refusal);
spisor_status anthropic_stream_decode_finish(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                             forebay_anthropic_events_answer *answer, spisor_refusal *refusal);
void anthropic_release_events(void *context, forebay_anthropic_events_answer *answer);
void anthropic_release_stream_decoder(void *context, forebay_anthropic_stream_decoder *decoder);

spisor_status anthropic_stream_encoder_open(void *context, forebay_anthropic_stream_encoder **encoder,
                                            spisor_refusal *refusal);
spisor_status anthropic_stream_encode(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                      forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
spisor_status anthropic_stream_encode_finish(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                             forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
void anthropic_release_stream_encoder(void *context, forebay_anthropic_stream_encoder *encoder);

spisor_status anthropic_error_envelope(void *context, const forebay_anthropic_error_argument *argument,
                                       forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
spisor_status anthropic_model_listing(void *context, const forebay_anthropic_model_listing_argument *argument,
                                      forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
spisor_status anthropic_model_lookup(void *context, const forebay_anthropic_model_lookup_argument *argument,
                                     forebay_anthropic_model_lookup_answer *answer, spisor_refusal *refusal);

#endif

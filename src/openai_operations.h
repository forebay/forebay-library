#ifndef OPENAI_OPERATIONS_H
#define OPENAI_OPERATIONS_H

#include "answer_storage.h"
#include "forebay/openai.h"
#include "spisor/definition.h"

/** The operations of the openai definition that live beside its streams, and what they share. */

/** The release of an answer held in a storage chain, doing nothing for NULL or an answer short of its shape. */
#define OPENAI_RELEASE_ANSWER(name, type, shape)                       \
    void name(void *context, type *answer) {                           \
        (void)context;                                                 \
        if (answer != NULL && spisor_has_shape(answer->size, shape)) { \
            forebay_storage_release(answer->storage);                  \
            SPISOR_CLEAR_ANSWER(answer, shape);                        \
        }                                                              \
    }

#define OPENAI_BODY_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_body_answer, storage)
#define OPENAI_LEFT_OUT_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_body_answer, left_out)

spisor_status openai_stream_decoder_open(void *context, forebay_openai_stream_decoder **decoder,
                                         spisor_refusal *refusal);
spisor_status openai_stream_decode(void *context, const forebay_openai_stream_decode_argument *argument,
                                   forebay_openai_events_answer *answer, spisor_refusal *refusal);
spisor_status openai_stream_decode_finish(void *context, const forebay_openai_stream_decode_argument *argument,
                                          forebay_openai_events_answer *answer, spisor_refusal *refusal);
void openai_release_events(void *context, forebay_openai_events_answer *answer);
void openai_release_stream_decoder(void *context, forebay_openai_stream_decoder *decoder);

spisor_status openai_stream_encoder_open(void *context, forebay_openai_stream_encoder **encoder,
                                         spisor_refusal *refusal);
spisor_status openai_stream_encode(void *context, const forebay_openai_stream_encode_argument *argument,
                                   forebay_openai_body_answer *answer, spisor_refusal *refusal);
spisor_status openai_stream_encode_finish(void *context, const forebay_openai_stream_encode_argument *argument,
                                          forebay_openai_body_answer *answer, spisor_refusal *refusal);
void openai_release_stream_encoder(void *context, forebay_openai_stream_encoder *encoder);
void openai_release_body(void *context, forebay_openai_body_answer *answer);

#endif

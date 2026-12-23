#ifndef RESPONSES_OPERATIONS_H
#define RESPONSES_OPERATIONS_H

#include "answer_storage.h"
#include "forebay/responses.h"
#include "spisor/definition.h"

/** The operations of the responses definition that live beside its streams, and what they share. */

/** The release of an answer held in a storage chain, doing nothing for NULL or an answer short of its shape. */
#define RESPONSES_RELEASE_ANSWER(name, type, shape)                    \
    void name(void *context, type *answer) {                           \
        (void)context;                                                 \
        if (answer != NULL && spisor_has_shape(answer->size, shape)) { \
            forebay_storage_release(answer->storage);                  \
            SPISOR_CLEAR_ANSWER(answer, shape);                        \
        }                                                              \
    }

spisor_status responses_stream_decoder_open(void *context, forebay_responses_stream_decoder **decoder,
                                            spisor_refusal *refusal);
spisor_status responses_stream_decode(void *context, const forebay_responses_stream_decode_argument *argument,
                                      forebay_responses_events_answer *answer, spisor_refusal *refusal);
spisor_status responses_stream_decode_finish(void *context, const forebay_responses_stream_decode_argument *argument,
                                             forebay_responses_events_answer *answer, spisor_refusal *refusal);
void responses_release_events(void *context, forebay_responses_events_answer *answer);
void responses_release_stream_decoder(void *context, forebay_responses_stream_decoder *decoder);

#endif

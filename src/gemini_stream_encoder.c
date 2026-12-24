#include <string.h>

#include "definition_support.h"
#include "gemini_operations.h"
#include "gemini_stream.h"
#include "ir_check.h"
#include "spisor/allocation.h"
#include "wire_body.h"
#include "wire_refusal.h"

#define ENCODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_stream_encode_argument, event_count)

spisor_status gemini_stream_encoder_open(void *context, forebay_gemini_stream_encoder **encoder,
                                         spisor_refusal *refusal) {
    (void)context;
    if (encoder == NULL || *encoder != NULL) {
        return spisor_refuse_shape(refusal, "gemini's stream_encoder_open");
    }
    forebay_gemini_stream_encoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *encoder = opened;
    return SPISOR_OK;
}

static spisor_status write_events(const forebay_gemini_stream_encode_argument *argument, gemini_encode_feed *feed,
                                  ir_problem *problem) {
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < argument->event_count; index++) {
        status = gemini_encode_event(feed, &argument->events[index], problem);
    }
    return status;
}

static spisor_status encode_events(const forebay_gemini_stream_encode_argument *argument,
                                   forebay_gemini_body_answer *answer, spisor_refusal *refusal,
                                   const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, GEMINI_BODY_ANSWER_SHAPE, answer->length)) {
        return spisor_refuse_shape(refusal, operation);
    }
    forebay_gemini_stream_encoder *encoder = argument->encoder;
    if (encoder == NULL) {
        return forebay_refuse_member(refusal, "encoder", "an encoder stream_encoder_open answered");
    }
    ir_problem problem;
    spisor_status status = ir_check_events(argument->events, argument->event_count, &problem);
    if (status != SPISOR_OK) {
        return status == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : status;
    }
    gemini_encode_feed feed;
    memset(&feed, 0, sizeof feed);
    if (!gemini_encode_state_copy(&encoder->state, &feed.state)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    wire_text text = {NULL, 0, NULL};
    status = write_events(argument, &feed, &problem);
    if (status == SPISOR_OK && !wire_text_copy(feed.text.bytes, feed.text.length, &text)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    spisor_memory_release(feed.text.bytes);
    if (status != SPISOR_OK) {
        gemini_encode_state_release(&feed.state);
        return status == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : status;
    }
    gemini_encode_state_release(&encoder->state);
    encoder->state = feed.state;
    answer->bytes = text.bytes;
    answer->length = text.length;
    answer->storage = text.storage;
    return SPISOR_OK;
}

spisor_status gemini_stream_encode(void *context, const forebay_gemini_stream_encode_argument *argument,
                                   forebay_gemini_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "gemini's stream_encode");
}

spisor_status gemini_stream_encode_finish(void *context, const forebay_gemini_stream_encode_argument *argument,
                                          forebay_gemini_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "gemini's stream_encode_finish");
}

void gemini_release_body(void *context, forebay_gemini_body_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, GEMINI_BODY_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, spisor_has_shape(answer->size, GEMINI_LEFT_OUT_SHAPE) ? GEMINI_LEFT_OUT_SHAPE
                                                                                     : GEMINI_BODY_ANSWER_SHAPE);
    }
}

void gemini_release_stream_encoder(void *context, forebay_gemini_stream_encoder *encoder) {
    (void)context;
    if (encoder != NULL) {
        gemini_encode_state_release(&encoder->state);
        spisor_memory_release(encoder);
    }
}

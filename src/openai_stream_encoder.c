#include "definition_support.h"
#include "ir_check.h"
#include "openai_operations.h"
#include "openai_stream.h"
#include "spisor/allocation.h"
#include "wire_body.h"
#include "wire_refusal.h"

#define ENCODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_stream_encode_argument, event_count)

spisor_status openai_stream_encoder_open(void *context, forebay_openai_stream_encoder **encoder,
                                         spisor_refusal *refusal) {
    (void)context;
    if (encoder == NULL || *encoder != NULL) {
        return spisor_refuse_shape(refusal, "openai's stream_encoder_open");
    }
    forebay_openai_stream_encoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *encoder = opened;
    return SPISOR_OK;
}

/** Writes every event into the feed; OK, MALFORMED with the writer's problem, or OUT_OF_MEMORY. */
static spisor_status write_events(const forebay_openai_stream_encode_argument *argument, openai_encode_feed *feed,
                                  ir_problem *problem) {
    for (size_t index = 0; index < argument->event_count; index++) {
        wire_writer writer = {SPISOR_OK, NULL};
        spisor_status status = openai_encode_event(feed, &argument->events[index], &writer);
        if (status == SPISOR_MALFORMED) {
            wire_writer_problem(&writer, problem);
        }
        if (status != SPISOR_OK) {
            return status;
        }
    }
    return SPISOR_OK;
}

static spisor_status encode_events(const forebay_openai_stream_encode_argument *argument,
                                   forebay_openai_body_answer *answer, spisor_refusal *refusal,
                                   const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, OPENAI_BODY_ANSWER_SHAPE, answer->length)) {
        return spisor_refuse_shape(refusal, operation);
    }
    forebay_openai_stream_encoder *encoder = argument->encoder;
    if (encoder == NULL) {
        return forebay_refuse_member(refusal, "encoder", "an encoder stream_encoder_open answered");
    }
    ir_problem problem;
    spisor_status status = ir_check_events(argument->events, argument->event_count, &problem);
    openai_encode_feed feed = {{NULL, 0, 0}, encoder->state, &encoder->state};
    wire_text text = {NULL, 0, NULL};
    if (status == SPISOR_OK) {
        status = write_events(argument, &feed, &problem);
    }
    if (status == SPISOR_OK && !wire_text_copy(feed.text.bytes, feed.text.length, &text)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    openai_encode_settle(&encoder->state, &feed.state, status == SPISOR_OK);
    spisor_memory_release(feed.text.bytes);
    if (status == SPISOR_OK) {
        answer->bytes = text.bytes;
        answer->length = text.length;
        answer->storage = text.storage;
    }
    return status == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : status;
}

spisor_status openai_stream_encode(void *context, const forebay_openai_stream_encode_argument *argument,
                                   forebay_openai_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "openai's stream_encode");
}

spisor_status openai_stream_encode_finish(void *context, const forebay_openai_stream_encode_argument *argument,
                                          forebay_openai_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "openai's stream_encode_finish");
}

void openai_release_body(void *context, forebay_openai_body_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, OPENAI_BODY_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, spisor_has_shape(answer->size, OPENAI_LEFT_OUT_SHAPE) ? OPENAI_LEFT_OUT_SHAPE
                                                                                     : OPENAI_BODY_ANSWER_SHAPE);
    }
}

void openai_release_stream_encoder(void *context, forebay_openai_stream_encoder *encoder) {
    (void)context;
    if (encoder != NULL) {
        spisor_memory_release(encoder->state.id);
        spisor_memory_release(encoder->state.model);
        spisor_memory_release(encoder->state.tool_calls.entries);
        spisor_memory_release(encoder);
    }
}

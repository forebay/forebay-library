#include "body_read.h"
#include "ir_check.h"
#include "responses_codec.h"
#include "responses_operations.h"
#include "wire_body.h"
#include "wire_refusal.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_body_argument, origin)
#define RESPONSE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_response_answer, storage)
#define ENCODE_REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_encode_request_argument, origin)
#define BODY_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_body_answer, gives_back_thinking)

static const void *read_response(body_reading *reading, const cJSON *root) {
    return responses_decode_response(reading, root);
}

/** Frees what the asking still holds and answers its body: the wire object, which it deletes, and what it left out. */
static spisor_status finish_body(responses_asking *asking, cJSON *wire, forebay_responses_body_answer *answer,
                                 spisor_refusal *refusal) {
    wire_text text = {NULL, 0, NULL};
    const char *left = NULL;
    spisor_status status = wire_body_text(asking->writer, wire, &text, refusal);
    int settled = left_out_settle(&asking->left, &text.storage, &left);
    if (status == SPISOR_OK && !settled) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status != SPISOR_OK) {
        forebay_storage_release(text.storage);
        return status;
    }
    answer->bytes = text.bytes;
    answer->length = text.length;
    answer->storage = text.storage;
    answer->left_out = left;
    answer->gives_back_thinking = asking->thinking_count > 0 ? 1u : 0u;
    return SPISOR_OK;
}

static spisor_status encode_request(void *context, const forebay_responses_encode_request_argument *argument,
                                    forebay_responses_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_REQUEST_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, BODY_ANSWER_SHAPE, answer->length)) {
        return spisor_refuse_shape(refusal, "responses' encode_request");
    }
    ir_problem problem;
    spisor_status checked = ir_check_request(argument->request, &problem);
    if (checked != SPISOR_OK) {
        return checked == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    responses_asking asking = {&writer, argument->origin, {{NULL, 0, 0}, 0}, 0};
    cJSON *wire = responses_encode_request_object(&asking, argument->request);
    return finish_body(&asking, wire, answer, refusal);
}

static spisor_status decode_response(void *context, const forebay_responses_body_argument *argument,
                                     forebay_responses_response_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, RESPONSE_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "responses' decode_response");
    }
    const void *response = NULL;
    spisor_status status = body_read_of(argument->bytes, argument->length, read_response, argument->origin, &response,
                                        &answer->storage, refusal);
    answer->response = status == SPISOR_OK ? response : NULL;
    return status;
}

static RESPONSES_RELEASE_ANSWER(release_body, forebay_responses_body_answer, BODY_ANSWER_SHAPE)
static RESPONSES_RELEASE_ANSWER(release_response, forebay_responses_response_answer, RESPONSE_ANSWER_SHAPE)

static const forebay_responses_definition definition = {
    sizeof(forebay_responses_definition),
    NULL,
    encode_request,
    decode_response,
    responses_stream_decoder_open,
    responses_stream_decode,
    responses_stream_decode_finish,
    release_body,
    release_response,
    responses_release_events,
    responses_release_stream_decoder,
    spisor_release_refusal,
};

FOREBAY_DEFINITION_API const void *forebay_responses_definition_of(void) {
    return &definition;
}

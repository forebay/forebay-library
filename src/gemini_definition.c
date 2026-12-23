#include "forebay/gemini.h"
#include "body_read.h"
#include "ir_check.h"
#include "ir_request.h"
#include "left_out.h"
#include "gemini_codec.h"
#include "gemini_operations.h"
#include "wire_body.h"
#include "wire_refusal.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_body_argument, length)
#define REQUEST_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_request_answer, storage)
#define RESPONSE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_response_answer, storage)
#define ENCODE_REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_encode_request_argument, request)
#define ENCODE_RESPONSE_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_encode_response_argument, response)

static const void *read_request(body_reading *reading, const cJSON *root) {
    return gemini_decode_request(reading, root);
}

static const void *read_response(body_reading *reading, const cJSON *root) {
    return gemini_decode_response(reading, root);
}

static spisor_status decode_request(void *context, const forebay_gemini_body_argument *argument,
                                    forebay_gemini_request_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, REQUEST_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "gemini's decode_request");
    }
    const void *request = NULL;
    spisor_status status =
        body_read(argument->bytes, argument->length, read_request, GEMINI_EXTENSION_EXTRA, &request, &answer->storage,
                  refusal);
    answer->request = status == SPISOR_OK ? request : NULL;
    return status;
}

static spisor_status decode_response(void *context, const forebay_gemini_body_argument *argument,
                                     forebay_gemini_response_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, RESPONSE_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "gemini's decode_response");
    }
    const void *response = NULL;
    spisor_status status =
        body_read(argument->bytes, argument->length, read_response, GEMINI_EXTENSION_EXTRA, &response, &answer->storage,
                  refusal);
    answer->response = status == SPISOR_OK ? response : NULL;
    return status;
}

/** Fills the answer with the JSON of a wire object the writer built, which it deletes; empty unless OK. */
static spisor_status finish_body(const wire_writer *writer, cJSON *wire, forebay_gemini_body_answer *answer,
                                 spisor_refusal *refusal) {
    wire_text text = {NULL, 0, NULL};
    spisor_status status = wire_body_text(writer, wire, &text, refusal);
    if (status == SPISOR_OK) {
        answer->bytes = text.bytes;
        answer->length = text.length;
        answer->storage = text.storage;
    }
    return status;
}

static int is_empty_body(const forebay_gemini_body_answer *answer) {
    return SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, GEMINI_BODY_ANSWER_SHAPE, answer->length);
}

/** Says what the format had no place for, to an answer that reaches it; the answer is empty again when memory runs out. */
static spisor_status tell_left_out(const forebay_ir_request *request, forebay_gemini_body_answer *answer) {
    if (!spisor_has_shape(answer->size, GEMINI_LEFT_OUT_SHAPE)) {
        return SPISOR_OK;
    }
    uint32_t kept = LEFT_OUT_KEEPS_TOP_K | LEFT_OUT_KEEPS_STOP_SEQUENCES;
    kept |= ir_effort_of(request) == NULL ? (uint32_t)LEFT_OUT_KEEPS_BUDGET : 0u;
    spisor_status status = left_out_tell(request, kept, "$gemini.", &answer->storage, &answer->left_out);
    if (status != SPISOR_OK) {
        gemini_release_body(NULL, answer);
    }
    return status;
}

static spisor_status encode_request(void *context, const forebay_gemini_encode_request_argument *argument,
                                    forebay_gemini_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_REQUEST_SHAPE) || !is_empty_body(answer)) {
        return spisor_refuse_shape(refusal, "gemini's encode_request");
    }
    ir_problem problem;
    spisor_status checked = ir_check_request(argument->request, &problem);
    if (checked != SPISOR_OK) {
        return checked == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = gemini_encode_request_object(&writer, argument->request);
    spisor_status status = finish_body(&writer, wire, answer, refusal);
    return status == SPISOR_OK ? tell_left_out(argument->request, answer) : status;
}

static spisor_status encode_response(void *context, const forebay_gemini_encode_response_argument *argument,
                                     forebay_gemini_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_RESPONSE_SHAPE) || !is_empty_body(answer)) {
        return spisor_refuse_shape(refusal, "gemini's encode_response");
    }
    ir_problem problem;
    spisor_status checked = ir_check_response(argument->response, &problem);
    if (checked != SPISOR_OK) {
        return checked == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = gemini_encode_response_object(&writer, argument->response);
    return finish_body(&writer, wire, answer, refusal);
}

static GEMINI_RELEASE_ANSWER(release_request, forebay_gemini_request_answer, REQUEST_ANSWER_SHAPE)
static GEMINI_RELEASE_ANSWER(release_response, forebay_gemini_response_answer, RESPONSE_ANSWER_SHAPE)

static const forebay_gemini_definition definition = {
    sizeof(forebay_gemini_definition),
    NULL,
    decode_request,
    encode_request,
    decode_response,
    encode_response,
    gemini_stream_decoder_open,
    gemini_stream_decode,
    gemini_stream_decode_finish,
    gemini_stream_encoder_open,
    gemini_stream_encode,
    gemini_stream_encode_finish,
    release_request,
    gemini_release_body,
    release_response,
    gemini_release_events,
    gemini_release_stream_decoder,
    gemini_release_stream_encoder,
    spisor_release_refusal,
};

FOREBAY_DEFINITION_API const void *forebay_gemini_definition_of(void) {
    return &definition;
}

#include "forebay/openai.h"
#include "ir_check.h"
#include "openai_codec.h"
#include "openai_operations.h"
#include "spisor/json_kind.h"
#include "wire_body.h"
#include "wire_refusal.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_body_argument, length)
#define REQUEST_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_request_answer, storage)
#define RESPONSE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_response_answer, storage)
#define ENCODE_REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_encode_request_argument, request)
#define ENCODE_RESPONSE_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_encode_response_argument, response)

static spisor_status refuse_not_json(spisor_refusal *refusal) {
    static const char detail[] =
        "the body is not JSON this library can read: it must be UTF-8 JSON text "
        "in which no string holds a NUL (\\u0000)";
    return spisor_refuse_as(refusal, SPISOR_MALFORMED, detail, "send a JSON body without a NUL in any string");
}

static spisor_status refuse_arguments(spisor_refusal *refusal) {
    static const char detail[] =
        "a tool call's function.arguments is not JSON this library can read, so its input cannot be read";
    return spisor_refuse_as(refusal, SPISOR_MALFORMED, detail,
                            "send each tool call's arguments as JSON text without a NUL in any string");
}

typedef const void *(*body_reader)(openai_reading *reading, const cJSON *root);

static const void *read_request(openai_reading *reading, const cJSON *root) {
    return openai_decode_request(reading, root);
}

static const void *read_response(openai_reading *reading, const cJSON *root) {
    return openai_decode_response(reading, root);
}

/** Reads a body with `read`; `*result` and `*storage` are set only when the status is OK. */
static spisor_status decode_body(const forebay_openai_body_argument *argument, body_reader read, const void **result,
                                 void **storage, spisor_refusal *refusal) {
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    static const uint8_t no_bytes[1] = {0};
    int out_of_memory = 0;
    cJSON *root = spisor_parse_json_reporting(argument->bytes == NULL ? no_bytes : argument->bytes, argument->length,
                                              &out_of_memory);
    if (root == NULL) {
        return out_of_memory ? SPISOR_OUT_OF_MEMORY : refuse_not_json(refusal);
    }
    void *chain = NULL;
    openai_reading reading = {{&chain, 0}, 0};
    const void *decoded = read(&reading, root);
    cJSON_Delete(root);
    if (decoded == NULL || reading.unreadable_arguments) {
        forebay_storage_release(chain);
        return decoded == NULL ? SPISOR_OUT_OF_MEMORY : refuse_arguments(refusal);
    }
    *result = decoded;
    *storage = chain;
    return SPISOR_OK;
}

static spisor_status decode_request(void *context, const forebay_openai_body_argument *argument,
                                    forebay_openai_request_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, REQUEST_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "openai's decode_request");
    }
    const void *request = NULL;
    spisor_status status = decode_body(argument, read_request, &request, &answer->storage, refusal);
    answer->request = status == SPISOR_OK ? request : NULL;
    return status;
}

static spisor_status decode_response(void *context, const forebay_openai_body_argument *argument,
                                     forebay_openai_response_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, RESPONSE_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "openai's decode_response");
    }
    const void *response = NULL;
    spisor_status status = decode_body(argument, read_response, &response, &answer->storage, refusal);
    answer->response = status == SPISOR_OK ? response : NULL;
    return status;
}

/** Fills the answer with the JSON of a wire object the writer built, which it deletes; empty unless OK. */
static spisor_status finish_body(const wire_writer *writer, cJSON *wire, forebay_openai_body_answer *answer,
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

static int is_empty_body(const forebay_openai_body_answer *answer) {
    return SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, OPENAI_BODY_ANSWER_SHAPE, answer->length);
}

static spisor_status encode_request(void *context, const forebay_openai_encode_request_argument *argument,
                                    forebay_openai_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_REQUEST_SHAPE) || !is_empty_body(answer)) {
        return spisor_refuse_shape(refusal, "openai's encode_request");
    }
    ir_problem problem;
    spisor_status checked = ir_check_request(argument->request, &problem);
    if (checked != SPISOR_OK) {
        return checked == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = openai_encode_request_object(&writer, argument->request);
    return finish_body(&writer, wire, answer, refusal);
}

static spisor_status encode_response(void *context, const forebay_openai_encode_response_argument *argument,
                                     forebay_openai_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_RESPONSE_SHAPE) || !is_empty_body(answer)) {
        return spisor_refuse_shape(refusal, "openai's encode_response");
    }
    ir_problem problem;
    spisor_status checked = ir_check_response(argument->response, &problem);
    if (checked != SPISOR_OK) {
        return checked == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = openai_encode_response_object(&writer, argument->response);
    return finish_body(&writer, wire, answer, refusal);
}

static OPENAI_RELEASE_ANSWER(release_request, forebay_openai_request_answer, REQUEST_ANSWER_SHAPE)
static OPENAI_RELEASE_ANSWER(release_response, forebay_openai_response_answer, RESPONSE_ANSWER_SHAPE)

static const forebay_openai_definition definition = {
    sizeof(forebay_openai_definition),
    NULL,
    decode_request,
    encode_request,
    decode_response,
    encode_response,
    openai_stream_decoder_open,
    openai_stream_decode,
    openai_stream_decode_finish,
    openai_stream_encoder_open,
    openai_stream_encode,
    openai_stream_encode_finish,
    release_request,
    openai_release_body,
    release_response,
    openai_release_events,
    openai_release_stream_decoder,
    openai_release_stream_encoder,
    spisor_release_refusal,
};

FOREBAY_DEFINITION_API const void *forebay_openai_definition_of(void) {
    return &definition;
}

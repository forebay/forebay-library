#include <string.h>

#include "anthropic_cut.h"
#include "anthropic_decode.h"
#include "anthropic_encode.h"
#include "anthropic_estimate.h"
#include "anthropic_marks.h"
#include "anthropic_operations.h"
#include "anthropic_rate_limit_reply.h"
#include "anthropic_request_answer.h"
#include "anthropic_reset_time.h"
#include "anthropic_route.h"
#include "body_read.h"
#include "definition_support.h"
#include "forebay/anthropic.h"
#include "left_out.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "naula/json.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_body_argument, length)
#define ENCODE_REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_encode_request_argument, request)
#define RESPONSE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_response_answer, storage)
#define ENCODE_RESPONSE_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_encode_response_argument, response)
#define BODY_SHARES_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_body_argument, shares_conversation)
#define RESPONSE_SHARES_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_encode_response_argument, shares_conversation)
#define OK_STATUS 200u
#define NO_STATUS 0u

static const void *read_response_body(body_reading *reading, const cJSON *root) {
    return anthropic_decode_response(&reading->reader, root);
}

/** The JSON a body holds, in `*root`; NULL unless OK. SPISOR_NONE, with no refusal, for bytes that are not JSON. */
static spisor_status parse_body(const forebay_anthropic_body_argument *argument, cJSON **root,
                                spisor_refusal *refusal) {
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    static const uint8_t no_bytes[1] = {0};
    const char *reason = NULL;
    naula_status parsed = naula_json_parse_keeping_last_value(argument->bytes == NULL ? no_bytes : argument->bytes,
                                                              argument->length, root, &reason);
    if (*root == NULL) {
        return parsed == NAULA_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : SPISOR_NONE;
    }
    return SPISOR_OK;
}

/** Reads a parsed request body; `*result` and `*storage` are set only when the status is OK. */
static spisor_status read_parsed(const cJSON *root, const void **result, void **storage) {
    void *chain = NULL;
    wire_reader reader = {&chain, 0, ANTHROPIC_EXTENSION_EXTRA};
    const void *decoded = anthropic_decode_request(&reader, root);
    if (decoded == NULL) {
        forebay_storage_release(chain);
        return SPISOR_OUT_OF_MEMORY;
    }
    *result = decoded;
    *storage = chain;
    return SPISOR_OK;
}

static spisor_status read_request_body(const forebay_anthropic_body_argument *argument, const cJSON *root,
                                       forebay_anthropic_request_answer *answer) {
    const void *request = NULL;
    spisor_status status = read_parsed(root, &request, &answer->storage);
    if (status == SPISOR_OK) {
        status = anthropic_answer_forwarded_headers(argument, answer);
    }
    if (status != SPISOR_OK) {
        forebay_storage_release(answer->storage);
        answer->storage = NULL;
    }
    answer->request = status == SPISOR_OK ? request : NULL;
    return status;
}

static int is_shared_request(const forebay_anthropic_body_argument *argument) {
    return spisor_has_shape(argument->size, BODY_SHARES_SHAPE) && argument->shares_conversation;
}

static int is_shared_response(const forebay_anthropic_encode_response_argument *argument) {
    return spisor_has_shape(argument->size, RESPONSE_SHARES_SHAPE) && argument->shares_conversation;
}

static spisor_status decode_request(void *context, const forebay_anthropic_body_argument *argument,
                                    forebay_anthropic_request_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !anthropic_request_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's decode_request");
    }
    spisor_status headers_checked = anthropic_check_forwarded_headers(argument, refusal);
    cJSON *root = NULL;
    spisor_status status = headers_checked == SPISOR_OK ? parse_body(argument, &root, refusal) : headers_checked;
    if (status == SPISOR_NONE) {
        status = anthropic_answer_invalid_request(answer, ANTHROPIC_UNREADABLE_BODY, refusal);
    } else if (status == SPISOR_OK && is_shared_request(argument) && !anthropic_take_marks_off(root)) {
        status = SPISOR_OUT_OF_MEMORY;
    } else if (status == SPISOR_OK) {
        status = cJSON_IsObject(root) ? read_request_body(argument, root, answer)
                                      : anthropic_answer_invalid_request(answer, ANTHROPIC_NO_OBJECT_BODY, refusal);
    }
    cJSON_Delete(root);
    return status;
}

static spisor_status decode_response(void *context, const forebay_anthropic_body_argument *argument,
                                     forebay_anthropic_response_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_ANSWER(answer, RESPONSE_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "anthropic's decode_response");
    }
    const void *response = NULL;
    spisor_status status =
        body_read(argument->bytes, argument->length, read_response_body, ANTHROPIC_EXTENSION_EXTRA, &response,
                  &answer->storage, refusal);
    answer->response = status == SPISOR_OK ? response : NULL;
    return status;
}

/** Says what the format had no place for, to an answer that reaches it; the answer is empty again when memory runs out. */
static spisor_status tell_left_out(const forebay_ir_request *request, forebay_anthropic_body_answer *answer) {
    if (!spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_anthropic_body_answer, left_out))) {
        return SPISOR_OK;
    }
    spisor_status status =
        left_out_tell(request, LEFT_OUT_KEEPS_ALL, "$anthropic.", &answer->storage, &answer->left_out);
    if (status != SPISOR_OK) {
        anthropic_release_body(NULL, answer);
    }
    return status;
}

static spisor_status encode_request(void *context, const forebay_anthropic_encode_request_argument *argument,
                                    forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_REQUEST_SHAPE) ||
        !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's encode_request");
    }
    ir_problem problem;
    spisor_status checked = ir_check_request(argument->request, &problem);
    if (checked == SPISOR_MALFORMED) {
        return ir_refuse_problem(refusal, &problem);
    }
    if (checked != SPISOR_OK) {
        return checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = anthropic_encode_request_object(&writer, argument->request);
    spisor_status status = anthropic_finish_reply(&writer, wire, NO_STATUS, answer, refusal);
    return status == SPISOR_OK ? tell_left_out(argument->request, answer) : status;
}

static spisor_status encode_response(void *context, const forebay_anthropic_encode_response_argument *argument,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_RESPONSE_SHAPE) ||
        !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's encode_response");
    }
    ir_problem problem;
    spisor_status checked = ir_check_response(argument->response, &problem);
    if (checked == SPISOR_MALFORMED) {
        return ir_refuse_problem(refusal, &problem);
    }
    if (checked != SPISOR_OK) {
        return checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = anthropic_encode_response_object(&writer, argument->response);
    if (writer.status == SPISOR_OK && is_shared_response(argument) && !anthropic_mark_response(wire)) {
        writer.status = SPISOR_OUT_OF_MEMORY;
    }
    return anthropic_finish_reply(&writer, wire, OK_STATUS, answer, refusal);
}

static spisor_status estimate_tokens(void *context, const forebay_anthropic_body_argument *argument,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) || !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's estimate_tokens");
    }
    cJSON *root = NULL;
    spisor_status status = parse_body(argument, &root, refusal);
    if (status == SPISOR_NONE || (status == SPISOR_OK && !cJSON_IsObject(root))) {
        status = forebay_refuse_member(refusal, "bytes", "the JSON object of a request");
    } else if (status == SPISOR_OK) {
        wire_writer writer = {SPISOR_OK, NULL};
        cJSON *wire = wire_new_object(&writer);
        wire_set_number(&writer, wire, "input_tokens", anthropic_estimated_tokens(root));
        status = anthropic_finish_reply(&writer, wire, OK_STATUS, answer, refusal);
    }
    cJSON_Delete(root);
    return status;
}

static ANTHROPIC_RELEASE_ANSWER(release_response, forebay_anthropic_response_answer, RESPONSE_ANSWER_SHAPE)

static const forebay_anthropic_definition definition = {
    sizeof(forebay_anthropic_definition),
    NULL,
    decode_request,
    encode_request,
    decode_response,
    encode_response,
    anthropic_stream_decoder_open,
    anthropic_stream_decode,
    anthropic_stream_decode_finish,
    anthropic_stream_encoder_open,
    anthropic_stream_encode,
    anthropic_stream_encode_finish,
    anthropic_error_envelope,
    anthropic_model_listing,
    anthropic_model_lookup,
    anthropic_rate_limit_reply,
    anthropic_release_request,
    anthropic_release_body,
    release_response,
    anthropic_release_events,
    anthropic_release_stream_decoder,
    anthropic_release_stream_encoder,
    anthropic_release_model_lookup,
    anthropic_release_reply,
    spisor_release_refusal,
    anthropic_route_request,
    anthropic_release_route,
    anthropic_reset_time,
    estimate_tokens,
    anthropic_own_service_body,
    anthropic_release_own_service_body,
    anthropic_prompt_models,
    anthropic_release_prompt_models,
};

FOREBAY_DEFINITION_API const void *forebay_anthropic_definition_of(void) {
    return &definition;
}

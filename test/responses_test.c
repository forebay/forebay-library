#include "responses_call.h"

#include "spisor/definition.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * The responses service through its definition: every vector in its direction, a stream decode vector's text also fed
 * split in two at every byte and one byte at a time, then the cases no vector writes: bodies that are no JSON, an IR
 * that breaks its header, and misused arguments and handles.
 */

#define VECTOR_COUNT 72

static void run_vector(const char *path) {
    cJSON *vector = spisor_vector_read(path);
    const cJSON *input_json = cJSON_GetObjectItemCaseSensitive(vector, "input");
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(vector, "output");
    const responses_direction *direction = responses_direction_of(vector);
    int refused = responses_vector_is_refused(vector);
    responses_input input = {0};
    if (vector == NULL || input_json == NULL || (output == NULL && !refused) || direction == NULL) {
        support_fail(path, "not a vector with an input, an output or a refusal, and a direction this service has");
    } else if (!direction->read_input(input_json, &input)) {
        support_fail(path, "the input is not one the test reads");
    } else if (refused) {
        responses_check_refused(direction, path, &input);
    } else {
        responses_check_direction(direction, path, &input, output);
        if (strcmp(direction->name, "decodeStream") == 0) {
            char label[1100];
            for (size_t offset = 0; offset <= input.joined_length; offset++) {
                size_t lengths[2] = {offset, input.joined_length - offset};
                snprintf(label, sizeof label, "%s split at %llu", path, (unsigned long long)offset);
                if (responses_input_cut(&input, lengths, 2)) {
                    responses_check_direction(direction, label, &input, output);
                }
            }
            size_t *ones = calloc(input.joined_length + 1, sizeof *ones);
            for (size_t index = 0; ones != NULL && index < input.joined_length; index++) {
                ones[index] = 1;
            }
            snprintf(label, sizeof label, "%s one byte at a time", path);
            if (ones != NULL && responses_input_cut(&input, ones, input.joined_length)) {
                responses_check_direction(direction, label, &input, output);
            }
            free(ones);
        }
    }
    responses_input_release(&input);
    cJSON_Delete(vector);
}

static void run_vectors(void) {
    char *list = support_read_text(RESPONSES_VECTOR_LIST);
    int count = 0;
    if (list == NULL) {
        support_fail("vector list", RESPONSES_VECTOR_LIST);
        return;
    }
    for (char *line = strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        run_vector(line);
        count++;
    }
    free(list);
    if (count != VECTOR_COUNT) {
        support_failf("vectors", "ran %d vectors, not %d", count, VECTOR_COUNT);
    }
}

/** A body decode_response refuses as MALFORMED, leaving the answer empty. */
static void refused_body(const char *label, const char *text) {
    forebay_responses_body_argument argument = responses_body_of(text);
    forebay_responses_response_answer response = SPISOR_INIT(forebay_responses_response_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (responses_definition()->decode_response(NULL, &argument, &response, &refusal) != SPISOR_MALFORMED ||
        response.response != NULL || response.storage != NULL || refusal.detail == NULL) {
        support_fail(label, "decode_response did not refuse it as MALFORMED");
    }
    responses_definition()->release_refusal(NULL, &refusal);
}

static void bodies_that_cannot_be_read_are_refused(void) {
    refused_body("text that is not JSON", "{\"model\":");
    refused_body("an empty body", "");
    refused_body("a string holding a NUL", "{\"model\":\"a\\u0000b\"}");
}

static void an_ir_breaking_its_header_is_refused(void) {
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_responses_encode_request_argument argument = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.request = &request;
    if (responses_definition()->encode_request(NULL, &argument, &body, &refusal) != SPISOR_MALFORMED ||
        body.bytes != NULL) {
        support_fail("a request with no model", "encode_request did not refuse it");
    }
    responses_definition()->release_refusal(NULL, &refusal);
}

/** A caller built against the request's first shape gets it written, and nothing past that shape is read. */
static void a_request_of_the_first_shape_is_read_no_further(void) {
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_responses_encode_request_argument argument = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    request.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_ir_request, extensions);
    request.model = "m";
    request.effort = "high";
    request.shows_thinking = 1;
    argument.request = &request;
    if (responses_definition()->encode_request(NULL, &argument, &body, &refusal) != SPISOR_OK || body.bytes == NULL ||
        strstr((const char *)body.bytes, "reasoning") != NULL) {
        support_fail("a request of the first shape", "its later members were read");
    }
    responses_definition()->release_body(NULL, &body);
}

/** Thinking is given out and taken back only by a caller that says who answers. */
static void without_an_origin_no_thinking_is_kept(void) {
    forebay_responses_body_argument argument = responses_body_of(
        "{\"id\":\"r\",\"model\":\"m\",\"status\":\"completed\",\"output\":[{\"type\":\"reasoning\",\"id\":\"rs\","
        "\"summary\":[],\"encrypted_content\":\"e\"}]}");
    forebay_responses_response_answer response = SPISOR_INIT(forebay_responses_response_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.origin = NULL;
    if (responses_definition()->decode_response(NULL, &argument, &response, &refusal) != SPISOR_OK ||
        response.response->content_count != 1 || response.response->content[0].signature != NULL) {
        support_fail("an answer of no origin", "its thinking carries a signature");
    }
    responses_definition()->release_response(NULL, &response);
}

static void misused_arguments_are_refused(void) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_responses_response_answer response = SPISOR_INIT(forebay_responses_response_answer);
    forebay_responses_events_answer events = SPISOR_INIT(forebay_responses_events_answer);
    forebay_responses_stream_decode_argument decode = SPISOR_INIT(forebay_responses_stream_decode_argument);
    forebay_responses_stream_decoder *decoder = NULL;
    if (responses_definition()->decode_response(NULL, NULL, &response, &refusal) != SPISOR_MALFORMED) {
        support_fail("a NULL argument", "decode_response did not refuse it");
    }
    responses_definition()->release_refusal(NULL, &refusal);
    if (responses_definition()->stream_decode(NULL, &decode, &events, &refusal) != SPISOR_MALFORMED) {
        support_fail("a NULL decoder", "stream_decode did not refuse it");
    }
    responses_definition()->release_refusal(NULL, &refusal);
    if (responses_definition()->stream_decoder_open(NULL, &decoder, &refusal) != SPISOR_OK ||
        responses_definition()->stream_decoder_open(NULL, &decoder, &refusal) != SPISOR_MALFORMED) {
        support_fail("a decoder handle already holding one", "stream_decoder_open did not refuse it");
    }
    responses_definition()->release_refusal(NULL, &refusal);
    responses_definition()->release_stream_decoder(NULL, decoder);
}

int main(void) {
    spisor_json_use_library_allocator();
    run_vectors();
    bodies_that_cannot_be_read_are_refused();
    an_ir_breaking_its_header_is_refused();
    a_request_of_the_first_shape_is_read_no_further();
    without_an_origin_no_thinking_is_kept();
    misused_arguments_are_refused();
    return support_summary("responses_test");
}

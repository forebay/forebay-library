#include "openai_call.h"

#include "spisor/json_allocation.h"

/**
 * @file
 * The openai service through its definition: every vector in its direction, a stream decode vector's text also fed
 * split in two at every byte and one byte at a time, then the cases no vector writes: bodies that are no JSON, an IR
 * that breaks its header, and misused arguments and handles.
 */

#define VECTOR_COUNT 104

static void run_vector(const char *path) {
    cJSON *vector = spisor_vector_read(path);
    const cJSON *input_json = cJSON_GetObjectItemCaseSensitive(vector, "input");
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(vector, "output");
    const openai_direction *direction = openai_direction_of(vector);
    int refused = openai_vector_is_refused(vector);
    openai_input input = {0};
    if (vector == NULL || input_json == NULL || (output == NULL && !refused) || direction == NULL) {
        support_fail(path, "not a vector with an input, an output or a refusal, and a direction this service has");
    } else if (!direction->read_input(input_json, &input)) {
        support_fail(path, "the input is not one the test reads");
    } else if (refused) {
        openai_check_refused(direction, path, &input);
    } else {
        openai_check_direction(direction, path, &input, output);
        if (strcmp(direction->name, "decodeStream") == 0) {
            char label[1100];
            for (size_t offset = 0; offset <= input.joined_length; offset++) {
                size_t lengths[2] = {offset, input.joined_length - offset};
                snprintf(label, sizeof label, "%s split at %llu", path, (unsigned long long)offset);
                if (openai_input_cut(&input, lengths, 2)) {
                    openai_check_direction(direction, label, &input, output);
                }
            }
            size_t *ones = calloc(input.joined_length + 1, sizeof *ones);
            for (size_t index = 0; ones != NULL && index < input.joined_length; index++) {
                ones[index] = 1;
            }
            snprintf(label, sizeof label, "%s one byte at a time", path);
            if (ones != NULL && openai_input_cut(&input, ones, input.joined_length)) {
                openai_check_direction(direction, label, &input, output);
            }
            free(ones);
        }
    }
    openai_input_release(&input);
    cJSON_Delete(vector);
}

static void run_vectors(void) {
    char *list = support_read_text(OPENAI_VECTOR_LIST);
    int count = 0;
    if (list == NULL) {
        support_fail("vector list", OPENAI_VECTOR_LIST);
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

/** A body decode_request and decode_response both refuse as MALFORMED, leaving the answer empty. */
static void refused_body(const char *label, const char *text) {
    forebay_openai_body_argument argument = openai_body_of(text);
    forebay_openai_request_answer request = SPISOR_INIT(forebay_openai_request_answer);
    forebay_openai_response_answer response = SPISOR_INIT(forebay_openai_response_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (openai_definition()->decode_request(NULL, &argument, &request, &refusal) != SPISOR_MALFORMED ||
        request.request != NULL || request.storage != NULL || refusal.detail == NULL) {
        support_fail(label, "decode_request did not refuse it as MALFORMED");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    if (openai_definition()->decode_response(NULL, &argument, &response, &refusal) != SPISOR_MALFORMED ||
        response.response != NULL || response.storage != NULL || refusal.detail == NULL) {
        support_fail(label, "decode_response did not refuse it as MALFORMED");
    }
    openai_definition()->release_refusal(NULL, &refusal);
}

static void bodies_that_cannot_be_read_are_refused(void) {
    refused_body("text that is not JSON", "{\"model\":");
    refused_body("an empty body", "");
    refused_body("a string holding a NUL", "{\"model\":\"a\\u0000b\"}");
}

static void an_ir_breaking_its_header_is_refused(void) {
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_openai_encode_request_argument argument = SPISOR_INIT(forebay_openai_encode_request_argument);
    forebay_openai_body_answer body = SPISOR_INIT(forebay_openai_body_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.request = &request;
    if (openai_definition()->encode_request(NULL, &argument, &body, &refusal) != SPISOR_MALFORMED ||
        body.bytes != NULL) {
        support_fail("a request with no model", "encode_request did not refuse it");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    forebay_ir_event event = {0};
    event.kind = 99;
    forebay_openai_stream_encoder *encoder = NULL;
    forebay_openai_stream_encode_argument encode = SPISOR_INIT(forebay_openai_stream_encode_argument);
    if (openai_definition()->stream_encoder_open(NULL, &encoder, &refusal) != SPISOR_OK) {
        support_fail("an event of no kind", "the encoder did not open");
    }
    encode.encoder = encoder;
    encode.events = &event;
    encode.event_count = 1;
    if (openai_definition()->stream_encode(NULL, &encode, &body, &refusal) != SPISOR_MALFORMED || body.bytes != NULL) {
        support_fail("an event of no kind", "stream_encode did not refuse it");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    openai_definition()->release_stream_encoder(NULL, encoder);
}

static void misused_arguments_are_refused(void) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_openai_request_answer request = SPISOR_INIT(forebay_openai_request_answer);
    forebay_openai_events_answer events = SPISOR_INIT(forebay_openai_events_answer);
    forebay_openai_stream_decode_argument decode = SPISOR_INIT(forebay_openai_stream_decode_argument);
    forebay_openai_stream_decoder *decoder = NULL;
    if (openai_definition()->decode_request(NULL, NULL, &request, &refusal) != SPISOR_MALFORMED) {
        support_fail("a NULL argument", "decode_request did not refuse it");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    if (openai_definition()->stream_decode(NULL, &decode, &events, &refusal) != SPISOR_MALFORMED) {
        support_fail("a NULL decoder", "stream_decode did not refuse it");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    if (openai_definition()->stream_decoder_open(NULL, &decoder, &refusal) != SPISOR_OK ||
        openai_definition()->stream_decoder_open(NULL, &decoder, &refusal) != SPISOR_MALFORMED) {
        support_fail("a decoder handle already holding one", "stream_decoder_open did not refuse it");
    }
    openai_definition()->release_refusal(NULL, &refusal);
    openai_definition()->release_stream_decoder(NULL, decoder);
}

/** Tool calls of ever new numbers, each in a feed of its own; how many were read before the stream was refused. */
static size_t calls_read_of(size_t calls) {
    forebay_openai_stream_decoder *decoder = NULL;
    size_t read = 0;
    spisor_status status = openai_definition()->stream_decoder_open(NULL, &decoder, NULL);
    while (status == SPISOR_OK && read < calls) {
        char frame[160];
        forebay_openai_stream_decode_argument argument = SPISOR_INIT(forebay_openai_stream_decode_argument);
        forebay_openai_events_answer events = SPISOR_INIT(forebay_openai_events_answer);
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
        int length = snprintf(frame, sizeof frame, "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":%u,"
                              "\"id\":\"c\",\"function\":{\"name\":\"f\"}}]}}]}\n\n", (unsigned)read);
        argument.decoder = decoder;
        argument.bytes = (const uint8_t *)frame;
        argument.length = (size_t)length;
        status = openai_definition()->stream_decode(NULL, &argument, &events, &refusal);
        read += status == SPISOR_OK ? 1u : 0u;
        if (status != SPISOR_OK && (status != SPISOR_MALFORMED || refusal.detail == NULL)) {
            support_failf("a stream of many calls", "call %u answered %d", (unsigned)read, (int)status);
        }
        openai_definition()->release_events(NULL, &events);
        openai_definition()->release_refusal(NULL, &refusal);
    }
    openai_definition()->release_stream_decoder(NULL, decoder);
    return read;
}

static void a_stream_is_read_up_to_a_sane_number_of_calls(void) {
    if (calls_read_of(300) != 300) {
        support_fail("300 calls in one answer", "were not all read");
    }
    if (calls_read_of(20000) > 4096) {
        support_fail("20000 calls in one answer", "were read past 4096");
    }
}

int main(void) {
    spisor_json_use_library_allocator();
    run_vectors();
    bodies_that_cannot_be_read_are_refused();
    an_ir_breaking_its_header_is_refused();
    misused_arguments_are_refused();
    a_stream_is_read_up_to_a_sane_number_of_calls();
    return support_summary("openai_test");
}

#ifndef FOREBAY_TEST_GEMINI_CALL_H
#define FOREBAY_TEST_GEMINI_CALL_H

#include "support.h"

#include "forebay/gemini.h"
#include "ir_json.h"
#include "spisor/json_kind.h"
#include "vector_reader.h"

/**
 * @file
 * The gemini service called through its definition, as a consumer calls it, with the IR and the wire JSON of the
 * vectors turned into the structs and bytes it takes and compared after the schema form `ir_codec_test` applies. A
 * decode vector's `input` is the wire body, printed to bytes, and its `output` the IR; an encode vector's `input` is
 * the IR and its `output` the wire body, compared as parsed JSON. A stream decode vector's `input` is the text chunks,
 * fed one per feed and then finished, and its `output` every event in order; a stream encode vector's `input` is the
 * events, written one per feed and then finished, and its `output` text chunks whose join is the whole text written,
 * compared byte for byte. A vector the service refuses has `refused` true in place of an `output`: its call answers
 * MALFORMED, a refusal saying why, and an answer left empty.
 */

static inline const forebay_gemini_definition *gemini_definition(void) {
    return (const forebay_gemini_definition *)forebay_gemini_definition_of();
}

/** One feed of a stream's text: `length` bytes at `bytes`. */
typedef struct gemini_piece {
    const char *bytes;
    size_t length;
} gemini_piece;

/** What a direction is called on: a body's text, a stream's pieces, or IR read into the arena. */
typedef struct gemini_input {
    char *printed;
    char *joined;
    size_t joined_length;
    gemini_piece *pieces;
    size_t piece_count;
    ir_json_arena arena;
    forebay_ir_request request;
    forebay_ir_response response;
    const forebay_ir_event *events;
    size_t event_count;
} gemini_input;

/** Every answer a whole stream through one handle gave, each feed's and the finish's, held until released. */
typedef struct gemini_stream_answer {
    uint32_t size;
    forebay_gemini_events_answer *events;
    forebay_gemini_body_answer *texts;
    size_t count;
} gemini_stream_answer;

/** Any answer a direction fills, begun empty with the size of its own kind by gemini_start_answer. */
typedef union gemini_answer {
    uint32_t size;
    forebay_gemini_request_answer request;
    forebay_gemini_response_answer response;
    forebay_gemini_body_answer body;
    gemini_stream_answer stream;
} gemini_answer;

/** One direction of the service as a vector names it. */
typedef struct gemini_direction {
    const char *name;
    uint32_t answer_size;
    int (*read_input)(const cJSON *json, gemini_input *input);
    spisor_status (*call)(const gemini_input *input, gemini_answer *answer, spisor_refusal *refusal);
    int (*matches)(const gemini_answer *answer, const cJSON *expected);
    void (*release)(gemini_answer *answer);
} gemini_direction;

static inline void gemini_input_release(gemini_input *input) {
    cJSON_free(input->printed);
    free(input->joined);
    free(input->pieces);
    ir_json_arena_release(&input->arena);
    *input = (gemini_input){0};
}

static inline void gemini_start_answer(const gemini_direction *direction, gemini_answer *answer) {
    memset(answer, 0, sizeof *answer);
    answer->size = direction->answer_size;
}

/** Whether the IR JSON `written`, in the schema form, is the IR JSON `expected` in its schema form. */
static inline int gemini_ir_json_equals(const cJSON *written, const cJSON *expected) {
    cJSON *written_form = ir_json_schema_form(written);
    cJSON *expected_form = ir_json_schema_form(expected);
    int same = written_form != NULL && expected_form != NULL && cJSON_Compare(expected_form, written_form, 1);
    if (!same && written_form != NULL && expected_form != NULL) {
        char *wanted = cJSON_PrintUnformatted(expected_form);
        char *got = cJSON_PrintUnformatted(written_form);
        fprintf(stderr, "  expected %s\n  actual   %s\n", wanted, got);
        cJSON_free(wanted);
        cJSON_free(got);
    }
    cJSON_Delete(written_form);
    cJSON_Delete(expected_form);
    return same;
}

/** Whether a body, parsed as JSON, equals the wire JSON `expected`. */
static inline int gemini_body_equals(const forebay_gemini_body_answer *answer, const cJSON *expected) {
    int out_of_memory = 0;
    cJSON *parsed = spisor_parse_json_reporting(answer->bytes, answer->length, &out_of_memory);
    int same = parsed != NULL && cJSON_Compare(parsed, expected, 1);
    if (!same) {
        char *wanted = cJSON_PrintUnformatted(expected);
        fprintf(stderr, "  expected %s\n  actual   %.*s\n", wanted, (int)answer->length, (const char *)answer->bytes);
        cJSON_free(wanted);
    }
    cJSON_Delete(parsed);
    return same;
}

static inline int gemini_read_wire_text(const cJSON *json, gemini_input *input) {
    *input = (gemini_input){0};
    input->printed = cJSON_PrintUnformatted(json);
    return input->printed != NULL;
}

static inline int gemini_read_request_input(const cJSON *json, gemini_input *input) {
    *input = (gemini_input){0};
    cJSON *form = ir_json_schema_form(json);
    spisor_status status = form == NULL ? SPISOR_OUT_OF_MEMORY : ir_json_read_request(form, &input->arena,
                                                                                      &input->request);
    cJSON_Delete(form);
    return status == SPISOR_OK;
}

static inline int gemini_read_response_input(const cJSON *json, gemini_input *input) {
    *input = (gemini_input){0};
    cJSON *form = ir_json_schema_form(json);
    spisor_status status = form == NULL ? SPISOR_OUT_OF_MEMORY : ir_json_read_response(form, &input->arena,
                                                                                       &input->response);
    cJSON_Delete(form);
    return status == SPISOR_OK;
}

static inline forebay_gemini_body_argument gemini_body_of(const char *text) {
    forebay_gemini_body_argument argument = SPISOR_INIT(forebay_gemini_body_argument);
    argument.bytes = (const uint8_t *)text;
    argument.length = strlen(text);
    return argument;
}

static inline spisor_status gemini_call_decode_request(const gemini_input *input, gemini_answer *answer,
                                                       spisor_refusal *refusal) {
    forebay_gemini_body_argument argument = gemini_body_of(input->printed);
    return gemini_definition()->decode_request(NULL, &argument, &answer->request, refusal);
}

static inline spisor_status gemini_call_decode_response(const gemini_input *input, gemini_answer *answer,
                                                        spisor_refusal *refusal) {
    forebay_gemini_body_argument argument = gemini_body_of(input->printed);
    return gemini_definition()->decode_response(NULL, &argument, &answer->response, refusal);
}

static inline spisor_status gemini_call_encode_request(const gemini_input *input, gemini_answer *answer,
                                                       spisor_refusal *refusal) {
    forebay_gemini_encode_request_argument argument = SPISOR_INIT(forebay_gemini_encode_request_argument);
    argument.request = &input->request;
    return gemini_definition()->encode_request(NULL, &argument, &answer->body, refusal);
}

static inline spisor_status gemini_call_encode_response(const gemini_input *input, gemini_answer *answer,
                                                        spisor_refusal *refusal) {
    forebay_gemini_encode_response_argument argument = SPISOR_INIT(forebay_gemini_encode_response_argument);
    argument.response = &input->response;
    return gemini_definition()->encode_response(NULL, &argument, &answer->body, refusal);
}

static inline int gemini_request_matches(const gemini_answer *answer, const cJSON *expected) {
    cJSON *written = NULL;
    int same = answer->request.request != NULL &&
               ir_json_write_request(answer->request.request, &written) == SPISOR_OK &&
               gemini_ir_json_equals(written, expected);
    cJSON_Delete(written);
    return same;
}

static inline int gemini_response_matches(const gemini_answer *answer, const cJSON *expected) {
    cJSON *written = NULL;
    int same = answer->response.response != NULL &&
               ir_json_write_response(answer->response.response, &written) == SPISOR_OK &&
               gemini_ir_json_equals(written, expected);
    cJSON_Delete(written);
    return same;
}

static inline int gemini_body_matches(const gemini_answer *answer, const cJSON *expected) {
    return gemini_body_equals(&answer->body, expected);
}

static inline void gemini_release_request(gemini_answer *answer) {
    gemini_definition()->release_request(NULL, &answer->request);
}

static inline void gemini_release_response(gemini_answer *answer) {
    gemini_definition()->release_response(NULL, &answer->response);
}

static inline void gemini_release_body(gemini_answer *answer) {
    gemini_definition()->release_body(NULL, &answer->body);
}

/** Cuts the input's `joined` text into consecutive pieces of the `count` lengths; 0 when memory runs out. */
static inline int gemini_input_cut(gemini_input *input, const size_t *lengths, size_t count) {
    free(input->pieces);
    input->pieces = calloc(count == 0 ? 1 : count, sizeof *input->pieces);
    input->piece_count = input->pieces == NULL ? 0 : count;
    size_t offset = 0;
    for (size_t index = 0; index < input->piece_count; index++) {
        input->pieces[index].bytes = input->joined + offset;
        input->pieces[index].length = lengths[index];
        offset += lengths[index];
    }
    return input->pieces != NULL;
}

/** A list of text chunks, joined into `joined` and cut where the list cuts them. */
static inline int gemini_read_stream_text(const cJSON *json, gemini_input *input) {
    *input = (gemini_input){0};
    if (!cJSON_IsArray(json)) {
        return 0;
    }
    size_t count = (size_t)cJSON_GetArraySize(json);
    size_t *lengths = calloc(count == 0 ? 1 : count, sizeof *lengths);
    size_t total = 0;
    size_t index = 0;
    const cJSON *chunk = NULL;
    cJSON_ArrayForEach(chunk, json) {
        const char *text = cJSON_GetStringValue(chunk);
        size_t length = text == NULL ? 0 : strlen(text);
        if (lengths != NULL) {
            lengths[index++] = length;
        }
        total += length;
    }
    input->joined = malloc(total + 1);
    if (lengths == NULL || input->joined == NULL) {
        free(lengths);
        support_fail("a stream text", "the test could not allocate its pieces");
        return 0;
    }
    size_t offset = 0;
    cJSON_ArrayForEach(chunk, json) {
        const char *text = cJSON_GetStringValue(chunk);
        size_t length = text == NULL ? 0 : strlen(text);
        memcpy(input->joined + offset, text == NULL ? "" : text, length);
        offset += length;
    }
    input->joined[total] = '\0';
    input->joined_length = total;
    int cut = gemini_input_cut(input, lengths, count);
    free(lengths);
    return cut;
}

static inline int gemini_read_events_input(const cJSON *json, gemini_input *input) {
    *input = (gemini_input){0};
    cJSON *form = ir_json_schema_form(json);
    spisor_status status =
        form == NULL ? SPISOR_OUT_OF_MEMORY : ir_json_read_events(form, &input->arena, &input->events,
                                                                  &input->event_count);
    cJSON_Delete(form);
    return status == SPISOR_OK;
}

static inline void gemini_release_stream_answers(gemini_answer *answer) {
    gemini_stream_answer *stream = &answer->stream;
    for (size_t index = 0; stream->events != NULL && index < stream->count; index++) {
        gemini_definition()->release_events(NULL, &stream->events[index]);
    }
    for (size_t index = 0; stream->texts != NULL && index < stream->count; index++) {
        gemini_definition()->release_body(NULL, &stream->texts[index]);
    }
    free(stream->events);
    free(stream->texts);
    stream->events = NULL;
    stream->texts = NULL;
    stream->count = 0;
}

/** Feeds one piece, the last when `finish` is 1, once more after OUT_OF_MEMORY, which leaves the decoder as it was. */
static inline spisor_status gemini_feed_decoder(forebay_gemini_stream_decoder *decoder, const gemini_piece *piece,
                                                int finish, forebay_gemini_events_answer *answer,
                                                spisor_refusal *refusal) {
    forebay_gemini_stream_decode_argument argument = SPISOR_INIT(forebay_gemini_stream_decode_argument);
    argument.decoder = decoder;
    argument.bytes = (const uint8_t *)piece->bytes;
    argument.length = piece->length;
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    for (int attempt = 0; attempt < 2 && status == SPISOR_OUT_OF_MEMORY; attempt++) {
        *answer = (forebay_gemini_events_answer)SPISOR_INIT(forebay_gemini_events_answer);
        status = finish ? gemini_definition()->stream_decode_finish(NULL, &argument, answer, refusal)
                        : gemini_definition()->stream_decode(NULL, &argument, answer, refusal);
        if (status == SPISOR_OUT_OF_MEMORY &&
            (answer->events != NULL || answer->event_count != 0 || answer->storage != NULL)) {
            support_fail("a stream decode", "an out-of-memory feed did not leave its answer empty");
        }
    }
    return status;
}

static inline spisor_status gemini_call_decode_stream(const gemini_input *input, gemini_answer *answer,
                                                      spisor_refusal *refusal) {
    static const gemini_piece nothing = {"", 0};
    forebay_gemini_stream_decoder *opened = NULL;
    spisor_status status = gemini_definition()->stream_decoder_open(NULL, &opened, refusal);
    gemini_stream_answer *stream = &answer->stream;
    stream->events = calloc(input->piece_count + 1, sizeof *stream->events);
    if (stream->events == NULL) {
        gemini_definition()->release_stream_decoder(NULL, opened);
        return SPISOR_OUT_OF_MEMORY;
    }
    stream->count = input->piece_count + 1;
    for (size_t index = 0; status == SPISOR_OK && index <= input->piece_count; index++) {
        int finish = index == input->piece_count;
        status = gemini_feed_decoder(opened, finish ? &nothing : &input->pieces[index], finish,
                                     &stream->events[index], refusal);
    }
    gemini_definition()->release_stream_decoder(NULL, opened);
    if (status != SPISOR_OK) {
        gemini_release_stream_answers(answer);
    }
    return status;
}

/** Writes one feed's events, the last when `finish` is 1, once more after OUT_OF_MEMORY, as the decoder's feed is. */
static inline spisor_status gemini_feed_encoder(forebay_gemini_stream_encoder *encoder, const forebay_ir_event *events,
                                                size_t count, int finish, forebay_gemini_body_answer *answer,
                                                spisor_refusal *refusal) {
    forebay_gemini_stream_encode_argument argument = SPISOR_INIT(forebay_gemini_stream_encode_argument);
    argument.encoder = encoder;
    argument.events = events;
    argument.event_count = count;
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    for (int attempt = 0; attempt < 2 && status == SPISOR_OUT_OF_MEMORY; attempt++) {
        *answer = (forebay_gemini_body_answer)SPISOR_INIT(forebay_gemini_body_answer);
        status = finish ? gemini_definition()->stream_encode_finish(NULL, &argument, answer, refusal)
                        : gemini_definition()->stream_encode(NULL, &argument, answer, refusal);
        if (status == SPISOR_OUT_OF_MEMORY &&
            (answer->bytes != NULL || answer->length != 0 || answer->storage != NULL)) {
            support_fail("a stream encode", "an out-of-memory feed did not leave its answer empty");
        }
    }
    return status;
}

static inline spisor_status gemini_call_encode_stream(const gemini_input *input, gemini_answer *answer,
                                                      spisor_refusal *refusal) {
    forebay_gemini_stream_encoder *opened = NULL;
    spisor_status status = gemini_definition()->stream_encoder_open(NULL, &opened, refusal);
    gemini_stream_answer *stream = &answer->stream;
    stream->texts = calloc(input->event_count + 1, sizeof *stream->texts);
    if (stream->texts == NULL) {
        gemini_definition()->release_stream_encoder(NULL, opened);
        return SPISOR_OUT_OF_MEMORY;
    }
    stream->count = input->event_count + 1;
    for (size_t index = 0; status == SPISOR_OK && index <= input->event_count; index++) {
        int finish = index == input->event_count;
        status = gemini_feed_encoder(opened, finish ? NULL : &input->events[index], finish ? 0 : 1, finish,
                                     &stream->texts[index], refusal);
    }
    gemini_definition()->release_stream_encoder(NULL, opened);
    if (status != SPISOR_OK) {
        gemini_release_stream_answers(answer);
    }
    return status;
}

static inline int gemini_stream_events_match(const gemini_answer *answer, const cJSON *expected) {
    const gemini_stream_answer *stream = &answer->stream;
    size_t total = 0;
    for (size_t index = 0; index < stream->count; index++) {
        total += stream->events[index].event_count;
    }
    forebay_ir_event *events = calloc(total == 0 ? 1 : total, sizeof *events);
    size_t filled = 0;
    for (size_t index = 0; events != NULL && index < stream->count; index++) {
        for (size_t event = 0; event < stream->events[index].event_count; event++) {
            events[filled++] = stream->events[index].events[event];
        }
    }
    cJSON *written = NULL;
    int same = events != NULL && ir_json_write_events(events, total, &written) == SPISOR_OK &&
               gemini_ir_json_equals(written, expected);
    cJSON_Delete(written);
    free(events);
    return same;
}

static inline int gemini_stream_text_matches(const gemini_answer *answer, const cJSON *expected) {
    const gemini_stream_answer *stream = &answer->stream;
    size_t length = 0;
    for (size_t index = 0; index < stream->count; index++) {
        length += stream->texts[index].length;
    }
    char *actual = malloc(length + 1);
    size_t offset = 0;
    for (size_t index = 0; actual != NULL && index < stream->count; index++) {
        if (stream->texts[index].length > 0) {
            memcpy(actual + offset, stream->texts[index].bytes, stream->texts[index].length);
        }
        offset += stream->texts[index].length;
    }
    if (actual != NULL) {
        actual[length] = '\0';
    }
    gemini_input wanted = {0};
    int same = gemini_read_stream_text(expected, &wanted) && actual != NULL && length == wanted.joined_length &&
               memcmp(actual, wanted.joined, length) == 0;
    if (!same) {
        fprintf(stderr, "  expected %s\n  actual   %s\n", wanted.joined == NULL ? "(none)" : wanted.joined,
                actual == NULL ? "(none)" : actual);
    }
    gemini_input_release(&wanted);
    free(actual);
    return same;
}

/** The direction a vector's `direction` member names, NULL for one this service does not have. */
static inline const gemini_direction *gemini_direction_named(const char *name) {
    static const gemini_direction directions[] = {
        {"decodeRequest", (uint32_t)sizeof(forebay_gemini_request_answer), gemini_read_wire_text,
         gemini_call_decode_request, gemini_request_matches, gemini_release_request},
        {"encodeRequest", (uint32_t)sizeof(forebay_gemini_body_answer), gemini_read_request_input,
         gemini_call_encode_request, gemini_body_matches, gemini_release_body},
        {"decodeResponse", (uint32_t)sizeof(forebay_gemini_response_answer), gemini_read_wire_text,
         gemini_call_decode_response, gemini_response_matches, gemini_release_response},
        {"encodeResponse", (uint32_t)sizeof(forebay_gemini_body_answer), gemini_read_response_input,
         gemini_call_encode_response, gemini_body_matches, gemini_release_body},
        {"decodeStream", (uint32_t)sizeof(gemini_stream_answer), gemini_read_stream_text, gemini_call_decode_stream,
         gemini_stream_events_match, gemini_release_stream_answers},
        {"encodeStream", (uint32_t)sizeof(gemini_stream_answer), gemini_read_events_input, gemini_call_encode_stream,
         gemini_stream_text_matches, gemini_release_stream_answers},
    };
    for (size_t index = 0; name != NULL && index < sizeof directions / sizeof directions[0]; index++) {
        if (strcmp(directions[index].name, name) == 0) {
            return &directions[index];
        }
    }
    return NULL;
}

static inline const gemini_direction *gemini_direction_of(const cJSON *vector) {
    return gemini_direction_named(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(vector, "direction")));
}

/** Whether every byte of an answer of `bytes` past its `size` is zero. */
static inline int gemini_answer_is_blank(const gemini_answer *answer, size_t bytes) {
    const unsigned char *byte = (const unsigned char *)answer;
    for (size_t index = sizeof(uint32_t); index < bytes; index++) {
        if (byte[index] != 0) {
            return 0;
        }
    }
    return 1;
}

/** Whether a vector is one the service refuses. */
static inline int gemini_vector_is_refused(const cJSON *vector) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(vector, "refused"));
}

/** Calls the direction on the input and requires MALFORMED, a refusal with a detail, and the answer left empty. */
static inline void gemini_check_refused(const gemini_direction *direction, const char *label,
                                        const gemini_input *input) {
    gemini_answer answer;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    gemini_start_answer(direction, &answer);
    spisor_status status = direction->call(input, &answer, &refusal);
    if (status != SPISOR_MALFORMED || refusal.detail == NULL ||
        !gemini_answer_is_blank(&answer, direction->answer_size)) {
        support_failf(label, "%s answered %d, not a MALFORMED refusal with the answer empty", direction->name,
                      (int)status);
    }
    direction->release(&answer);
    gemini_definition()->release_refusal(NULL, &refusal);
}

/** Calls the direction on the input and requires OK with an answer that matches `expected`. */
static inline void gemini_check_direction(const gemini_direction *direction, const char *label,
                                          const gemini_input *input, const cJSON *expected) {
    gemini_answer answer;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    gemini_start_answer(direction, &answer);
    spisor_status status = direction->call(input, &answer, &refusal);
    if (status != SPISOR_OK) {
        support_failf(label, "%s answered %d", direction->name, (int)status);
    } else if (!direction->matches(&answer, expected)) {
        support_failf(label, "%s did not answer the expected one", direction->name);
    }
    direction->release(&answer);
    gemini_definition()->release_refusal(NULL, &refusal);
}

#endif

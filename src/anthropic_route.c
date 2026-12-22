#include "anthropic_route.h"

#include <string.h>

#include "anthropic_operations.h"
#include "ascii_case.h"
#include "definition_support.h"
#include "spisor/definition.h"

#define ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_route_argument, path)
#define ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_route_answer, storage)
#define KEY_HEADERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_route_answer, key_header_count)

#define MODELS_PATH "/v1/models"

/** The segments a route is told by, and the bytes of each that are read, more than the longest name has. */
#define READ_SEGMENTS 3
#define SEGMENT_LENGTH 16

static int is_path(const char *path, size_t length, const char *wanted) {
    return length == strlen(wanted) && strncmp(path, wanted, length) == 0;
}

static int has_prefix(const char *path, size_t length, const char *prefix) {
    size_t prefix_length = strlen(prefix);
    return length >= prefix_length && strncmp(path, prefix, prefix_length) == 0;
}

/** What an upstream may read a path as: its first segments, and what in it may name a prompt. */
typedef struct path_reading {
    char segments[READ_SEGMENTS][SEGMENT_LENGTH];
    size_t count;
    int names_prompt;
    int is_plain;
} path_reading;

static int hex_value(char digit) {
    char lower = ascii_lower(digit);
    if (lower >= '0' && lower <= '9') {
        return lower - '0';
    }
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

/** The character at `*index` with its escape decoded and a backslash as a slash, moving past it. */
static char read_character(const char *path, size_t length, size_t *index) {
    char read = path[(*index)++];
    if (read == '%' && *index + 1 < length && hex_value(path[*index]) >= 0 && hex_value(path[*index + 1]) >= 0) {
        read = (char)(hex_value(path[*index]) * 16 + hex_value(path[*index + 1]));
        *index += 2;
    }
    return read == '\\' ? '/' : read;
}

/** Counts a segment into the reading, unless it is empty or `.`, which an upstream leaves out. */
static void read_segment(path_reading *reading, const char *segment) {
    if (segment[0] == '\0' || strcmp(segment, ".") == 0) {
        return;
    }
    reading->is_plain = reading->is_plain && strcmp(segment, "..") != 0;
    reading->names_prompt = reading->names_prompt || ascii_equals_ignoring_case(segment, "messages") ||
                            ascii_equals_ignoring_case(segment, "complete");
    if (reading->count < READ_SEGMENTS) {
        memcpy(reading->segments[reading->count], segment, SEGMENT_LENGTH);
    }
    reading->count++;
}

/** @implNote A segment is read only as far as a name routing knows could reach; a longer one matches none. */
static path_reading read_path(const char *path, size_t length) {
    path_reading reading = {{{0}}, 0, 0, length > 0 && path[0] == '/'};
    char segment[SEGMENT_LENGTH] = {0};
    size_t filled = 0;
    for (size_t index = 0; index < length;) {
        char read = read_character(path, length, &index);
        if (read == '/') {
            read_segment(&reading, segment);
            memset(segment, 0, sizeof segment);
            filled = 0;
        } else if (filled < SEGMENT_LENGTH - 1) {
            segment[filled++] = read == '\0' ? ' ' : read;
        }
    }
    read_segment(&reading, segment);
    return reading;
}

static int is_below_messages(const path_reading *reading, const char *name) {
    return reading->is_plain && reading->count >= 3 && strcmp(reading->segments[0], "v1") == 0 &&
           strcmp(reading->segments[1], "messages") == 0 && strcmp(reading->segments[2], name) == 0;
}

static int is_messages(const path_reading *reading) {
    return reading->is_plain && reading->count == 2 && strcmp(reading->segments[0], "v1") == 0 &&
           strcmp(reading->segments[1], "messages") == 0;
}

static int carries_no_body(const char *method) {
    static const char *const methods[] = {"GET", "HEAD", "OPTIONS", "DELETE"};
    return ascii_is_one_of_ignoring_case(method, methods, sizeof methods / sizeof methods[0]);
}

/** Whether a body sent there may be a prompt: a request that only might be is never sent to an upstream as if not. */
static int may_carry_prompt(const char *method, const path_reading *reading) {
    if (is_below_messages(reading, "batches")) {
        return 1;
    }
    return !carries_no_body(method) && (!reading->is_plain || reading->names_prompt ||
                                        ascii_equals_ignoring_case(reading->segments[0], "v1"));
}

static uint32_t prompt_kind_of(const char *method, const path_reading *reading) {
    int is_post = ascii_equals_ignoring_case(method, "POST");
    if (is_post && is_messages(reading)) {
        return FOREBAY_ANTHROPIC_ROUTE_MESSAGES;
    }
    if (is_post && reading->count == 3 && is_below_messages(reading, "count_tokens")) {
        return FOREBAY_ANTHROPIC_ROUTE_COUNT_TOKENS;
    }
    return may_carry_prompt(method, reading) ? FOREBAY_ANTHROPIC_ROUTE_OTHER_PROMPT
                                             : FOREBAY_ANTHROPIC_ROUTE_PASS_THROUGH;
}

static uint32_t kind_of(const char *method, const char *path, size_t length) {
    int is_get = ascii_equals_ignoring_case(method, "GET");
    if (is_get && (is_path(path, length, MODELS_PATH) || is_path(path, length, MODELS_PATH "/"))) {
        return FOREBAY_ANTHROPIC_ROUTE_MODEL_LIST;
    }
    if (is_get && has_prefix(path, length, MODELS_PATH "/")) {
        return FOREBAY_ANTHROPIC_ROUTE_MODEL_LOOKUP;
    }
    path_reading reading = read_path(path, length);
    return prompt_kind_of(method, &reading);
}

static void fill_key_headers(forebay_anthropic_route_answer *answer) {
    static const char *const key_headers[] = {"x-api-key"};
    if (spisor_has_shape(answer->size, KEY_HEADERS_SHAPE)) {
        answer->key_headers = key_headers;
        answer->key_header_count = sizeof key_headers / sizeof key_headers[0];
    }
}

static void clear_key_headers(forebay_anthropic_route_answer *answer) {
    if (spisor_has_shape(answer->size, KEY_HEADERS_SHAPE)) {
        answer->key_headers = NULL;
        answer->key_header_count = 0;
    }
}

static int is_empty_answer(const forebay_anthropic_route_answer *answer) {
    return SPISOR_IS_EMPTY_ANSWER(answer, ANSWER_SHAPE) &&
           (!spisor_has_shape(answer->size, KEY_HEADERS_SHAPE) || answer->key_header_count == 0);
}

static spisor_status fill_route(const forebay_anthropic_route_argument *argument,
                                forebay_anthropic_route_answer *answer) {
    size_t length = strcspn(argument->path, "?");
    uint32_t kind = kind_of(argument->method, argument->path, length);
    if (kind == FOREBAY_ANTHROPIC_ROUTE_MODEL_LOOKUP) {
        size_t id_start = strlen(MODELS_PATH "/");
        char *id = forebay_storage_allocate(&answer->storage, length - id_start + 1);
        if (id == NULL) {
            return SPISOR_OUT_OF_MEMORY;
        }
        memcpy(id, argument->path + id_start, length - id_start);
        answer->model_id = id;
    }
    answer->kind = kind;
    fill_key_headers(answer);
    return SPISOR_OK;
}

spisor_status anthropic_route_request(void *context, const forebay_anthropic_route_argument *argument,
                                      forebay_anthropic_route_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ARGUMENT_SHAPE) ||
        !is_empty_answer(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's route_request");
    }
    if (!forebay_is_text(argument->method)) {
        return forebay_refuse_member(refusal, "method", "an HTTP method, such as POST");
    }
    if (argument->path == NULL) {
        return forebay_refuse_member(refusal, "path", "a text");
    }
    spisor_status status = fill_route(argument, answer);
    if (status != SPISOR_OK) {
        forebay_storage_release(answer->storage);
        answer->storage = NULL;
    }
    return status;
}

void anthropic_release_route(void *context, forebay_anthropic_route_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, ANSWER_SHAPE);
        clear_key_headers(answer);
    }
}

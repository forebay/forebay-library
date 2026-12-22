#include "anthropic_route.h"

#include <string.h>

#include "anthropic_operations.h"
#include "ascii_case.h"
#include "definition_support.h"
#include "spisor/definition.h"

#define ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_route_argument, path)
#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_route_argument, has_body)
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

/**
 * What an upstream may read a path as: its first segments, whether one of them names a prompt, and whether it reads the
 * same for every upstream.
 */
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

/**
 * The character at `*index` with its escape decoded and a backslash as a slash, moving past it.
 *
 * @implNote An escaped percent sign leaves the path no plain one: an upstream decoding it twice reads another.
 */
static char read_character(const char *path, size_t length, size_t *index, path_reading *reading) {
    char read = path[(*index)++];
    if (read == '%' && *index + 1 < length && hex_value(path[*index]) >= 0 && hex_value(path[*index + 1]) >= 0) {
        read = (char)(hex_value(path[*index]) * 16 + hex_value(path[*index + 1]));
        *index += 2;
        reading->is_plain = reading->is_plain && read != '%';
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
        char read = read_character(path, length, &index, &reading);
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

static int is_read(const char *method) {
    static const char *const methods[] = {"GET", "HEAD", "OPTIONS", "DELETE"};
    return ascii_is_one_of_ignoring_case(method, methods, sizeof methods / sizeof methods[0]);
}

/** A request as it is told apart: `length` the path's without its query, and whether it came with a body. */
typedef struct route_request {
    const char *method;
    const char *path;
    size_t length;
    int has_body;
} route_request;

/** Whether the query holds more than the one flag Claude Code sends, which text could hide in. */
static int may_query_hold_text(const route_request *request) {
    const char *query = request->path + request->length;
    return query[0] != '\0' && strcmp(query, "?") != 0 && strcmp(query, "?beta=true") != 0;
}

/**
 * Whether Claude Code needs to write there and no such body holds a conversation: its telemetry, its login and its
 * account's settings.
 *
 * @implNote `/api/claude_cli_feedback` and the shared transcripts are left out, since both carry one.
 */
static int is_needed_write(const route_request *request) {
    static const char *const paths[] = {
        "/api/event_logging/batch",          "/api/event_logging/v2/batch",
        "/api/claude_code/metrics",          "/api/oauth/claude_cli/create_api_key",
        "/api/oauth/account/settings",       "/api/oauth/account/grove_notice_viewed",
    };
    for (size_t index = 0; index < sizeof paths / sizeof paths[0]; index++) {
        if (is_path(request->path, request->length, paths[index])) {
            return 1;
        }
    }
    return 0;
}

/** Whether the request may carry a prompt: one that only might is never sent to an upstream as if it did not. */
static int may_carry_prompt(const route_request *request, const path_reading *reading) {
    if (is_below_messages(reading, "batches")) {
        return 1;
    }
    if (request->has_body || !is_read(request->method)) {
        return !is_needed_write(request);
    }
    return (!reading->is_plain || reading->names_prompt) && may_query_hold_text(request);
}

static uint32_t prompt_kind_of(const route_request *request, const path_reading *reading) {
    int is_post = ascii_equals_ignoring_case(request->method, "POST");
    if (is_post && is_messages(reading)) {
        return FOREBAY_ANTHROPIC_ROUTE_MESSAGES;
    }
    if (is_post && reading->count == 3 && is_below_messages(reading, "count_tokens")) {
        return FOREBAY_ANTHROPIC_ROUTE_COUNT_TOKENS;
    }
    return may_carry_prompt(request, reading) ? FOREBAY_ANTHROPIC_ROUTE_OTHER_PROMPT
                                             : FOREBAY_ANTHROPIC_ROUTE_PASS_THROUGH;
}

static uint32_t kind_of(const route_request *request) {
    const char *path = request->path;
    size_t length = request->length;
    int is_get = ascii_equals_ignoring_case(request->method, "GET");
    if (is_get && (is_path(path, length, MODELS_PATH) || is_path(path, length, MODELS_PATH "/"))) {
        return FOREBAY_ANTHROPIC_ROUTE_MODEL_LIST;
    }
    if (is_get && has_prefix(path, length, MODELS_PATH "/")) {
        return FOREBAY_ANTHROPIC_ROUTE_MODEL_LOOKUP;
    }
    path_reading reading = read_path(path, length);
    return prompt_kind_of(request, &reading);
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
    int has_body = !spisor_has_shape(argument->size, BODY_SHAPE) || argument->has_body != 0;
    const route_request request = {argument->method, argument->path, length, has_body};
    uint32_t kind = kind_of(&request);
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

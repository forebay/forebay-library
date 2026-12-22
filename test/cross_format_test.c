#include "support.h"

#include "forebay/anthropic.h"
#include "forebay/gemini.h"
#include "forebay/openai.h"
#include "spisor/json_allocation.h"
#include "json_of.h"
#include "vector_reader.h"

/**
 * @file
 * Every wire format's decode vectors through every format's encoder: a request, a response, and a stream fed whole and
 * byte by byte. The IR a decoder answers is valid, so every encoder must take it: no refusal, no `$` key on the wire
 * written (a note is a service's own, and only a key the same format's body itself held may come back), and the
 * members the target format requires present.
 */

/** Bytes a service wrote, held until its release. */
typedef struct written {
    const uint8_t *bytes;
    size_t length;
    void *storage;
} written;

/** What a service read: one of a request, a response or events, and the storage holding it until its release. */
typedef struct decoded {
    const forebay_ir_request *request;
    const forebay_ir_response *response;
    const forebay_ir_event *events;
    size_t event_count;
    void *storage;
} decoded;

/** A service's codec operations, each called through its own definition with its own types. */
typedef struct service {
    const char *name;
    const char *vector_list;
    spisor_status (*decode_request)(const char *text, size_t length, decoded *read);
    spisor_status (*decode_response)(const char *text, size_t length, decoded *read);
    spisor_status (*encode_request)(const forebay_ir_request *request, written *body, char *detail, size_t size);
    spisor_status (*encode_response)(const forebay_ir_response *response, written *body, char *detail,
                                     size_t size);
    void (*release_request)(decoded *read);
    void (*release_response)(decoded *read);
    void (*release_body)(written *body);
    void *(*open_decoder)(void);
    void *(*open_encoder)(void);
    spisor_status (*stream_decode)(void *decoder, const char *bytes, size_t length, int last, decoded *read);
    spisor_status (*stream_encode)(void *encoder, const decoded *events, int last, written *body, char *detail,
                                   size_t size);
    void (*release_events)(decoded *read);
    void (*release_decoder)(void *decoder);
    void (*release_encoder)(void *encoder);
} service;

static void keep_detail(const spisor_refusal *refusal, char *detail, size_t size) {
    snprintf(detail, size, "%s", refusal->detail == NULL ? "" : refusal->detail);
}

#define SERVICE_OPERATIONS(NAME)                                                                                       \
    static const forebay_##NAME##_definition *NAME##_operations(void) {                                                \
        return (const forebay_##NAME##_definition *)forebay_##NAME##_definition_of();                                  \
    }                                                                                                                  \
    static spisor_status NAME##_decode_request(const char *text, size_t length, decoded *read) {                       \
        forebay_##NAME##_body_argument argument = {                                                                    \
            .size = sizeof argument,                                                                                   \
            .bytes = (const uint8_t *)text,                                                                            \
            .length = length                                                                                           \
        };                                                                                                             \
        forebay_##NAME##_request_answer answer = {.size = sizeof answer};                                              \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = NAME##_operations()->decode_request(NULL, &argument, &answer, &refusal);                \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        read->request = answer.request;                                                                                \
        read->storage = answer.storage;                                                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static spisor_status NAME##_decode_response(const char *text, size_t length, decoded *read) {                      \
        forebay_##NAME##_body_argument argument = {                                                                    \
            .size = sizeof argument,                                                                                   \
            .bytes = (const uint8_t *)text,                                                                            \
            .length = length                                                                                           \
        };                                                                                                             \
        forebay_##NAME##_response_answer answer = {.size = sizeof answer};                                             \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = NAME##_operations()->decode_response(NULL, &argument, &answer, &refusal);               \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        read->response = answer.response;                                                                              \
        read->storage = answer.storage;                                                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static spisor_status NAME##_encode_request(const forebay_ir_request *request, written *body, char *detail,         \
                                               size_t size) {                                                          \
        forebay_##NAME##_encode_request_argument argument = {.size = sizeof argument, .request = request};             \
        forebay_##NAME##_body_answer answer = {.size = sizeof answer};                                                 \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = NAME##_operations()->encode_request(NULL, &argument, &answer, &refusal);                \
        keep_detail(&refusal, detail, size);                                                                           \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        *body = (written){answer.bytes, answer.length, answer.storage};                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static spisor_status NAME##_encode_response(const forebay_ir_response *response, written *body, char *detail,      \
                                                size_t size) {                                                         \
        forebay_##NAME##_encode_response_argument argument = {.size = sizeof argument, .response = response};          \
        forebay_##NAME##_body_answer answer = {.size = sizeof answer};                                                 \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = NAME##_operations()->encode_response(NULL, &argument, &answer, &refusal);               \
        keep_detail(&refusal, detail, size);                                                                           \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        *body = (written){answer.bytes, answer.length, answer.storage};                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static void NAME##_release_request(decoded *read) {                                                                \
        forebay_##NAME##_request_answer answer = {                                                                     \
            .size = sizeof answer,                                                                                     \
            .request = read->request,                                                                                  \
            .storage = read->storage                                                                                   \
        };                                                                                                             \
        NAME##_operations()->release_request(NULL, &answer);                                                           \
    }                                                                                                                  \
    static void NAME##_release_response(decoded *read) {                                                               \
        forebay_##NAME##_response_answer answer = {                                                                    \
            .size = sizeof answer,                                                                                     \
            .response = read->response,                                                                                \
            .storage = read->storage                                                                                   \
        };                                                                                                             \
        NAME##_operations()->release_response(NULL, &answer);                                                          \
    }                                                                                                                  \
    static void NAME##_release_body(written *body) {                                                                   \
        forebay_##NAME##_body_answer answer = {                                                                        \
            .size = sizeof answer,                                                                                     \
            .bytes = body->bytes,                                                                                      \
            .length = body->length,                                                                                    \
            .storage = body->storage                                                                                   \
        };                                                                                                             \
        NAME##_operations()->release_body(NULL, &answer);                                                              \
    }                                                                                                                  \
    static void *NAME##_open_decoder(void) {                                                                           \
        forebay_##NAME##_stream_decoder *decoder = NULL;                                                               \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        NAME##_operations()->stream_decoder_open(NULL, &decoder, &refusal);                                            \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        return decoder;                                                                                                \
    }                                                                                                                  \
    static void *NAME##_open_encoder(void) {                                                                           \
        forebay_##NAME##_stream_encoder *encoder = NULL;                                                               \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        NAME##_operations()->stream_encoder_open(NULL, &encoder, &refusal);                                            \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        return encoder;                                                                                                \
    }                                                                                                                  \
    static spisor_status NAME##_stream_decode(void *decoder, const char *bytes, size_t length, int last,               \
                                              decoded *read) {                                                         \
        forebay_##NAME##_stream_decode_argument argument = {                                                           \
            sizeof argument,                                                                                           \
            decoder,                                                                                                   \
            (const uint8_t *)bytes,                                                                                    \
            length                                                                                                     \
        };                                                                                                             \
        forebay_##NAME##_events_answer answer = {sizeof answer, NULL, 0, NULL};                                        \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = last ? NAME##_operations()->stream_decode_finish(NULL, &argument, &answer, &refusal)    \
                                    : NAME##_operations()->stream_decode(NULL, &argument, &answer, &refusal);          \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        read->events = answer.events;                                                                                  \
        read->event_count = answer.event_count;                                                                        \
        read->storage = answer.storage;                                                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static spisor_status NAME##_stream_encode(void *encoder, const decoded *events, int last, written *body,           \
                                              char *detail, size_t size) {                                             \
        forebay_##NAME##_stream_encode_argument argument = {sizeof argument, encoder, events->events,                  \
                                                            events->event_count};                                      \
        forebay_##NAME##_body_answer answer = {.size = sizeof answer};                                                 \
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);                                                          \
        spisor_status status = last ? NAME##_operations()->stream_encode_finish(NULL, &argument, &answer, &refusal)    \
                                    : NAME##_operations()->stream_encode(NULL, &argument, &answer, &refusal);          \
        keep_detail(&refusal, detail, size);                                                                           \
        NAME##_operations()->release_refusal(NULL, &refusal);                                                          \
        *body = (written){answer.bytes, answer.length, answer.storage};                                                \
        return status;                                                                                                 \
    }                                                                                                                  \
    static void NAME##_release_events(decoded *read) {                                                                 \
        forebay_##NAME##_events_answer answer = {sizeof answer, read->events, read->event_count, read->storage};       \
        NAME##_operations()->release_events(NULL, &answer);                                                            \
    }                                                                                                                  \
    static void NAME##_release_decoder(void *decoder) {                                                                \
        NAME##_operations()->release_stream_decoder(NULL, decoder);                                                    \
    }                                                                                                                  \
    static void NAME##_release_encoder(void *encoder) {                                                                \
        NAME##_operations()->release_stream_encoder(NULL, encoder);                                                    \
    }                                                                                                                  \
    static service NAME##_service(const char *vector_list) {                                                           \
        service result = {#NAME,                                                                                       \
                          vector_list,                                                                                 \
                          NAME##_decode_request,                                                                       \
                          NAME##_decode_response,                                                                      \
                          NAME##_encode_request,                                                                       \
                          NAME##_encode_response,                                                                      \
                          NAME##_release_request,                                                                      \
                          NAME##_release_response,                                                                     \
                          NAME##_release_body,                                                                         \
                          NAME##_open_decoder,                                                                         \
                          NAME##_open_encoder,                                                                         \
                          NAME##_stream_decode,                                                                        \
                          NAME##_stream_encode,                                                                        \
                          NAME##_release_events,                                                                       \
                          NAME##_release_decoder,                                                                      \
                          NAME##_release_encoder};                                                                     \
        return result;                                                                                                 \
    }

SERVICE_OPERATIONS(anthropic)
SERVICE_OPERATIONS(openai)
SERVICE_OPERATIONS(gemini)

#define SERVICE_COUNT 3

static service services[SERVICE_COUNT];

/** Whether a member holds a tool's schema, whose `$` keys are JSON Schema's own. */
static int is_schema(const char *key) {
    return key != NULL && (strcmp(key, "input_schema") == 0 || strcmp(key, "parameters") == 0 ||
                           strcmp(key, "parametersJsonSchema") == 0);
}

/** Collects the `$` keys of a JSON tree, those of a schema left out. */
static void dollar_keys_of(const cJSON *json, cJSON *keys) {
    const cJSON *child = NULL;
    cJSON_ArrayForEach(child, json) {
        if (cJSON_IsObject(json) && child->string != NULL && child->string[0] == '$' &&
            cJSON_GetObjectItemCaseSensitive(keys, child->string) == NULL) {
            cJSON_AddTrueToObject(keys, child->string);
        }
        if (!is_schema(child->string)) {
            dollar_keys_of(child, keys);
        }
    }
}

/** Fails for every `$` key of `written` that `allowed` does not hold. */
static void check_no_notes(const char *label, const cJSON *written, const cJSON *allowed) {
    cJSON *keys = cJSON_CreateObject();
    dollar_keys_of(written, keys);
    const cJSON *key = NULL;
    cJSON_ArrayForEach(key, keys) {
        if (allowed == NULL || cJSON_GetObjectItemCaseSensitive(allowed, key->string) == NULL) {
            support_failf(label, "wrote the note %s to the wire", key->string);
        }
    }
    cJSON_Delete(keys);
}

static int has_member(const cJSON *json, const char *member) {
    return cJSON_GetObjectItemCaseSensitive(json, member) != NULL;
}

/** Fails for each member of the comma-separated `members` the body lacks. */
static void check_members(const char *label, const cJSON *body, const char *members) {
    char member[64];
    for (const char *at = members; *at != '\0';) {
        size_t length = strcspn(at, ",");
        snprintf(member, sizeof member, "%.*s", (int)length, at);
        if (!has_member(body, member)) {
            support_failf(label, "wrote no %s", member);
        }
        at += length + (at[length] == ',' ? 1 : 0);
    }
}

/** Whether `member` is one of the comma-separated `members`. */
static int is_among(const char *member, const char *members) {
    size_t length = strlen(member);
    for (const char *at = members; *at != '\0';) {
        size_t span = strcspn(at, ",");
        if (span == length && strncmp(at, member, length) == 0) {
            return 1;
        }
        at += span + (at[span] == ',' ? 1 : 0);
    }
    return 0;
}

/** Fails for each top-level member of a body written from another format that the target format does not define. */
static void check_known_members(const char *label, const cJSON *body, const char *known) {
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, body) {
        if (!is_among(member->string, known)) {
            support_failf(label, "wrote %s, which another format's body carried", member->string);
        }
    }
}

static const char *known_request_members(const service *target) {
    if (strcmp(target->name, "anthropic") == 0) {
        return "model,messages,system,max_tokens,temperature,top_p,top_k,stop_sequences,stream,tools,tool_choice,"
               "thinking,metadata";
    }
    if (strcmp(target->name, "openai") == 0) {
        return "model,messages,tools,tool_choice,max_tokens,max_completion_tokens,temperature,top_p,stop,stream,"
               "stream_options";
    }
    return "contents,systemInstruction,tools,toolConfig,generationConfig";
}

static const char *known_response_members(const service *target) {
    if (strcmp(target->name, "anthropic") == 0) {
        return "id,type,role,content,model,stop_reason,stop_sequence,usage";
    }
    if (strcmp(target->name, "openai") == 0) {
        return "id,model,choices,usage";
    }
    return "responseId,candidates,usageMetadata,modelVersion";
}

static const char *required_request_members(const service *target) {
    if (strcmp(target->name, "gemini") == 0) {
        return "contents";
    }
    return "model,messages";
}

static const char *required_response_members(const service *target) {
    if (strcmp(target->name, "anthropic") == 0) {
        return "id,type,role,content,model,stop_reason";
    }
    return strcmp(target->name, "openai") == 0 ? "id,model,choices" : "candidates";
}

/** The `$` keys the source body held, which the same format may write back; NULL for another format. */
static cJSON *allowed_notes(const service *source, const service *target, const cJSON *input) {
    cJSON *keys = cJSON_CreateObject();
    if (source == target) {
        dollar_keys_of(input, keys);
    }
    return keys;
}

/** Fails for an Anthropic message whose role is not `user` or `assistant`, the only two that wire takes. */
static void check_anthropic_roles(const char *label, const cJSON *body) {
    const cJSON *message = NULL;
    cJSON_ArrayForEach(message, cJSON_GetObjectItemCaseSensitive(body, "messages")) {
        const char *role = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(message, "role"));
        if (role == NULL || (strcmp(role, "user") != 0 && strcmp(role, "assistant") != 0)) {
            support_failf(label, "wrote a message of role %s", role == NULL ? "none" : role);
        }
    }
}

/** Whether every content block is text, which an OpenAI response writes as one string. */
static int is_text_only(const forebay_ir_response *response) {
    for (size_t index = 0; index < response->content_count; index++) {
        if (response->content[index].kind != FOREBAY_IR_BLOCK_TEXT) {
            return 0;
        }
    }
    return response->content_count > 0;
}

/** Fails for an OpenAI response of text blocks only whose content is not a string. */
static void check_openai_text_content(const char *label, const cJSON *body) {
    const cJSON *choice = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(body, "choices"), 0);
    const cJSON *message = cJSON_GetObjectItemCaseSensitive(choice, "message");
    if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(message, "content"))) {
        support_fail(label, "wrote a text-only response's content as no string");
    }
}

static void check_body(const char *label, const service *source, const service *target, const cJSON *input,
                       const written *body, const char *members, const char *known) {
    cJSON *written = json_of(body->bytes, body->length);
    if (written == NULL) {
        support_fail(label, "wrote no JSON");
        return;
    }
    cJSON *allowed = allowed_notes(source, target, input);
    check_no_notes(label, written, allowed);
    check_members(label, written, members);
    if (source != target) {
        check_known_members(label, written, known);
    }
    if (strcmp(target->name, "anthropic") == 0) {
        check_anthropic_roles(label, written);
        if (source != target && cJSON_GetObjectItemCaseSensitive(written, "messages") != NULL &&
            !has_member(written, "max_tokens")) {
            support_fail(label, "wrote a request without max_tokens");
        }
    }
    cJSON_Delete(allowed);
    cJSON_Delete(written);
}

static void cross_request(const char *path, const service *source, const cJSON *input) {
    char *text = cJSON_PrintUnformatted(input);
    decoded read = {NULL, NULL, NULL, 0, NULL};
    if (source->decode_request(text, strlen(text), &read) != SPISOR_OK) {
        cJSON_free(text);
        return;
    }
    for (size_t index = 0; index < SERVICE_COUNT; index++) {
        const service *target = &services[index];
        char label[1200];
        char detail[512];
        snprintf(label, sizeof label, "%s to %s", path, target->name);
        written body = {NULL, 0, NULL};
        spisor_status status = target->encode_request(read.request, &body, detail, sizeof detail);
        int refused_for_max_tokens = status == SPISOR_MALFORMED && strcmp(target->name, "anthropic") == 0 &&
                                     !read.request->has_max_tokens && strstr(detail, "max_tokens") != NULL;
        if (refused_for_max_tokens) {
            target->release_body(&body);
            continue;
        }
        if (status != SPISOR_OK) {
            support_failf(label, "encode_request refused a valid IR: %d %s", (int)status, detail);
        } else {
            check_body(label, source, target, input, &body, required_request_members(target),
                       known_request_members(target));
        }
        target->release_body(&body);
    }
    source->release_request(&read);
    cJSON_free(text);
}

static void cross_response(const char *path, const service *source, const cJSON *input) {
    char *text = cJSON_PrintUnformatted(input);
    decoded read = {NULL, NULL, NULL, 0, NULL};
    if (source->decode_response(text, strlen(text), &read) != SPISOR_OK) {
        cJSON_free(text);
        return;
    }
    for (size_t index = 0; index < SERVICE_COUNT; index++) {
        const service *target = &services[index];
        char label[1200];
        char detail[512];
        snprintf(label, sizeof label, "%s to %s", path, target->name);
        written body = {NULL, 0, NULL};
        spisor_status status = target->encode_response(read.response, &body, detail, sizeof detail);
        int blocked = source == target && read.response->content_count == 0;
        if (status != SPISOR_OK) {
            support_failf(label, "encode_response refused a valid IR: %d %s", (int)status, detail);
        } else {
            check_body(label, source, target, input, &body, blocked ? "" : required_response_members(target),
                       known_response_members(target));
            if (source != target && strcmp(target->name, "openai") == 0 && is_text_only(read.response)) {
                cJSON *wire = json_of(body.bytes, body.length);
                check_openai_text_content(label, wire);
                cJSON_Delete(wire);
            }
        }
        target->release_body(&body);
    }
    source->release_response(&read);
    cJSON_free(text);
}

/** Checks every `data:` payload of a stream's text: JSON with no `$` key, `[DONE]` aside. */
static void check_stream_text(const char *label, const char *text, size_t length, const cJSON *allowed) {
    const char *at = text;
    const char *end = text + length;
    while (at < end) {
        const char *newline = memchr(at, '\n', (size_t)(end - at));
        size_t line = newline == NULL ? (size_t)(end - at) : (size_t)(newline - at);
        if (line > 6 && strncmp(at, "data: ", 6) == 0 && !(line == 12 && strncmp(at + 6, "[DONE]", 6) == 0)) {
            cJSON *data = json_of(at + 6, line - 6);
            if (data == NULL) {
                support_failf(label, "wrote a frame that is no JSON: %.*s", (int)line, at);
            } else {
                check_no_notes(label, data, allowed);
            }
            cJSON_Delete(data);
        }
        at += line + 1;
    }
}

/** Feeds `text` to the source's decoder in pieces of `piece` bytes and the events to the target's encoder. */
static void cross_stream_fed(const char *label, const service *source, const service *target, const char *text,
                             size_t length, size_t piece, const cJSON *allowed) {
    void *decoder = source->open_decoder();
    void *encoder = target->open_encoder();
    int failed = 0;
    for (size_t offset = 0; !failed && offset <= length;) {
        size_t take = length - offset < piece ? length - offset : piece;
        int last = offset + take >= length;
        decoded events = {NULL, NULL, NULL, 0, NULL};
        spisor_status status = source->stream_decode(decoder, text + offset, take, last, &events);
        if (status == SPISOR_OK) {
            char detail[512];
            written body = {NULL, 0, NULL};
            status = target->stream_encode(encoder, &events, last, &body, detail, sizeof detail);
            if (status != SPISOR_OK) {
                support_failf(label, "stream_encode refused valid events: %d %s", (int)status, detail);
                failed = 1;
            } else {
                check_stream_text(label, (const char *)body.bytes, body.length, allowed);
            }
            target->release_body(&body);
        } else {
            support_failf(label, "stream_decode refused a stream its vector decodes: %d", (int)status);
            failed = 1;
        }
        source->release_events(&events);
        offset += take;
        if (last) {
            break;
        }
    }
    target->release_encoder(encoder);
    source->release_decoder(decoder);
}

static void cross_stream(const char *path, const service *source, const cJSON *input) {
    size_t length = 0;
    const cJSON *chunk = NULL;
    cJSON_ArrayForEach(chunk, input) {
        length += strlen(cJSON_GetStringValue(chunk) == NULL ? "" : cJSON_GetStringValue(chunk));
    }
    char *text = calloc(length + 1, 1);
    cJSON_ArrayForEach(chunk, input) {
        if (cJSON_GetStringValue(chunk) != NULL) {
            strcat(text, cJSON_GetStringValue(chunk));
        }
    }
    for (size_t index = 0; text != NULL && index < SERVICE_COUNT; index++) {
        const service *target = &services[index];
        cJSON *allowed = cJSON_CreateObject();
        char label[1200];
        snprintf(label, sizeof label, "%s to %s whole", path, target->name);
        cross_stream_fed(label, source, target, text, length, length + 1, allowed);
        snprintf(label, sizeof label, "%s to %s byte by byte", path, target->name);
        cross_stream_fed(label, source, target, text, length, 1, allowed);
        cJSON_Delete(allowed);
    }
    free(text);
}

static int cross_vector(const char *path, const service *source) {
    cJSON *vector = spisor_vector_read(path);
    const char *direction = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(vector, "direction"));
    const cJSON *input = cJSON_GetObjectItemCaseSensitive(vector, "input");
    int run = 0;
    if (direction != NULL && input != NULL && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(vector, "refused"))) {
        if (strcmp(direction, "decodeRequest") == 0) {
            cross_request(path, source, input);
            run = 1;
        } else if (strcmp(direction, "decodeResponse") == 0) {
            cross_response(path, source, input);
            run = 1;
        } else if (strcmp(direction, "decodeStream") == 0) {
            cross_stream(path, source, input);
            run = 1;
        }
    }
    cJSON_Delete(vector);
    return run;
}

int main(void) {
    spisor_json_use_library_allocator();
    services[0] = anthropic_service(ANTHROPIC_VECTOR_LIST);
    services[1] = openai_service(OPENAI_VECTOR_LIST);
    services[2] = gemini_service(GEMINI_VECTOR_LIST);
    int run = 0;
    for (size_t index = 0; index < SERVICE_COUNT; index++) {
        char *list = support_read_text(services[index].vector_list);
        if (list == NULL) {
            support_fail("vector list", services[index].vector_list);
            continue;
        }
        for (char *line = strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
            run += cross_vector(line, &services[index]);
        }
        free(list);
    }
    if (run == 0) {
        support_fail("vectors", "no decode vector was crossed");
    }
    return support_summary("cross_format_test");
}

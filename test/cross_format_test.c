#include "support.h"

#include "forebay/anthropic.h"
#include "forebay/gemini.h"
#include "forebay/openai.h"
#include "spisor/json_allocation.h"
#include "spisor/json_kind.h"
#include "vector_reader.h"

/**
 * @file
 * Every wire format's decode vectors through every format's encoder: a request, a response, and a stream fed whole and
 * byte by byte. The IR a decoder answers is valid, so every encoder must take it: no refusal, no `$` key on the wire
 * written (a note is a service's own, and only a key the same format's body itself held may come back), and the
 * members the target format requires present.
 *
 * @implNote The three definitions lay out the operations this test calls identically, size and context first and the
 * stream encoder's finish last, and their argument and answer structs share the first shape, so one table of
 * `forebay_openai_definition` reaches all three; the releases sit at other offsets in anthropic's and are taken from
 * its own struct.
 */

typedef struct service {
    const char *name;
    const char *vector_list;
    const forebay_openai_definition *ops;
    void (*release_request)(void *context, forebay_openai_request_answer *answer);
    void (*release_body)(void *context, forebay_openai_body_answer *answer);
    void (*release_response)(void *context, forebay_openai_response_answer *answer);
    void (*release_events)(void *context, forebay_openai_events_answer *answer);
    void (*release_decoder)(void *context, forebay_openai_stream_decoder *decoder);
    void (*release_encoder)(void *context, forebay_openai_stream_encoder *encoder);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
} service;

static service anthropic_service(void) {
    const forebay_anthropic_definition *anthropic = forebay_anthropic_definition_of();
    service result = {"anthropic", ANTHROPIC_VECTOR_LIST, (const forebay_openai_definition *)anthropic,
                      (void (*)(void *, forebay_openai_request_answer *))anthropic->release_request,
                      (void (*)(void *, forebay_openai_body_answer *))anthropic->release_body,
                      (void (*)(void *, forebay_openai_response_answer *))anthropic->release_response,
                      (void (*)(void *, forebay_openai_events_answer *))anthropic->release_events,
                      (void (*)(void *, forebay_openai_stream_decoder *))anthropic->release_stream_decoder,
                      (void (*)(void *, forebay_openai_stream_encoder *))anthropic->release_stream_encoder,
                      anthropic->release_refusal};
    return result;
}

static service openai_shaped_service(const char *name, const char *list, const forebay_openai_definition *ops) {
    service result = {name,
                      list,
                      ops,
                      ops->release_request,
                      ops->release_body,
                      ops->release_response,
                      ops->release_events,
                      ops->release_stream_decoder,
                      ops->release_stream_encoder,
                      ops->release_refusal};
    return result;
}

#define SERVICE_COUNT 3

static service services[SERVICE_COUNT];

/** Collects the `$` keys of a JSON tree. */
static void dollar_keys_of(const cJSON *json, cJSON *keys) {
    const cJSON *child = NULL;
    cJSON_ArrayForEach(child, json) {
        if (cJSON_IsObject(json) && child->string != NULL && child->string[0] == '$' &&
            cJSON_GetObjectItemCaseSensitive(keys, child->string) == NULL) {
            cJSON_AddTrueToObject(keys, child->string);
        }
        dollar_keys_of(child, keys);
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
        return "model,messages,tools,tool_choice,max_tokens,max_completion_tokens,temperature,top_p,stop,stream";
    }
    return "model,contents,systemInstruction,tools,toolConfig,generationConfig";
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

static void check_body(const char *label, const service *source, const service *target, const cJSON *input,
                       const forebay_openai_body_answer *body, const char *members, const char *known) {
    int out_of_memory = 0;
    cJSON *written = spisor_parse_json_reporting(body->bytes, body->length, &out_of_memory);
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
    cJSON_Delete(allowed);
    cJSON_Delete(written);
}

static void cross_request(const char *path, const service *source, const cJSON *input) {
    char *text = cJSON_PrintUnformatted(input);
    forebay_openai_body_argument argument = {sizeof argument, (const uint8_t *)text, strlen(text)};
    forebay_openai_request_answer decoded = {sizeof decoded, NULL, NULL};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (source->ops->decode_request(NULL, &argument, &decoded, &refusal) != SPISOR_OK) {
        source->release_refusal(NULL, &refusal);
        cJSON_free(text);
        return;
    }
    for (size_t index = 0; index < SERVICE_COUNT; index++) {
        const service *target = &services[index];
        char label[1200];
        snprintf(label, sizeof label, "%s to %s", path, target->name);
        forebay_openai_encode_request_argument encode = {sizeof encode, decoded.request};
        forebay_openai_body_answer body = {sizeof body, NULL, 0, NULL};
        spisor_status status = target->ops->encode_request(NULL, &encode, &body, &refusal);
        if (status != SPISOR_OK) {
            support_failf(label, "encode_request refused a valid IR: %d %s", (int)status,
                          refusal.detail == NULL ? "" : refusal.detail);
        } else {
            check_body(label, source, target, input, &body, required_request_members(target),
                       known_request_members(target));
        }
        target->release_body(NULL, &body);
        target->release_refusal(NULL, &refusal);
    }
    source->release_request(NULL, &decoded);
    cJSON_free(text);
}

static void cross_response(const char *path, const service *source, const cJSON *input) {
    char *text = cJSON_PrintUnformatted(input);
    forebay_openai_body_argument argument = {sizeof argument, (const uint8_t *)text, strlen(text)};
    forebay_openai_response_answer decoded = {sizeof decoded, NULL, NULL};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (source->ops->decode_response(NULL, &argument, &decoded, &refusal) != SPISOR_OK) {
        source->release_refusal(NULL, &refusal);
        cJSON_free(text);
        return;
    }
    for (size_t index = 0; index < SERVICE_COUNT; index++) {
        const service *target = &services[index];
        char label[1200];
        snprintf(label, sizeof label, "%s to %s", path, target->name);
        forebay_openai_encode_response_argument encode = {sizeof encode, decoded.response};
        forebay_openai_body_answer body = {sizeof body, NULL, 0, NULL};
        spisor_status status = target->ops->encode_response(NULL, &encode, &body, &refusal);
        int blocked = source == target && decoded.response->content_count == 0;
        if (status != SPISOR_OK) {
            support_failf(label, "encode_response refused a valid IR: %d %s", (int)status,
                          refusal.detail == NULL ? "" : refusal.detail);
        } else {
            check_body(label, source, target, input, &body, blocked ? "" : required_response_members(target),
                       known_response_members(target));
        }
        target->release_body(NULL, &body);
        target->release_refusal(NULL, &refusal);
    }
    source->release_response(NULL, &decoded);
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
            int out_of_memory = 0;
            cJSON *data = spisor_parse_json_reporting((const uint8_t *)at + 6, line - 6, &out_of_memory);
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
    forebay_openai_stream_decoder *decoder = NULL;
    forebay_openai_stream_encoder *encoder = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    source->ops->stream_decoder_open(NULL, &decoder, &refusal);
    target->ops->stream_encoder_open(NULL, &encoder, &refusal);
    int failed = 0;
    for (size_t offset = 0; !failed && offset <= length;) {
        size_t take = length - offset < piece ? length - offset : piece;
        int last = offset + take >= length;
        forebay_openai_stream_decode_argument decode = {sizeof decode, decoder, (const uint8_t *)text + offset, take};
        forebay_openai_events_answer events = {sizeof events, NULL, 0, NULL};
        spisor_status status = last ? source->ops->stream_decode_finish(NULL, &decode, &events, &refusal)
                                    : source->ops->stream_decode(NULL, &decode, &events, &refusal);
        source->release_refusal(NULL, &refusal);
        if (status == SPISOR_OK) {
            forebay_openai_stream_encode_argument encode = {sizeof encode, encoder, events.events,
                                                            events.event_count};
            forebay_openai_body_answer body = {sizeof body, NULL, 0, NULL};
            status = last ? target->ops->stream_encode_finish(NULL, &encode, &body, &refusal)
                          : target->ops->stream_encode(NULL, &encode, &body, &refusal);
            if (status != SPISOR_OK) {
                support_failf(label, "stream_encode refused valid events: %d %s", (int)status,
                              refusal.detail == NULL ? "" : refusal.detail);
                failed = 1;
            } else {
                check_stream_text(label, (const char *)body.bytes, body.length, allowed);
            }
            target->release_body(NULL, &body);
            target->release_refusal(NULL, &refusal);
        } else {
            failed = 1;
        }
        source->release_events(NULL, &events);
        offset += take;
        if (last) {
            break;
        }
    }
    target->release_encoder(NULL, encoder);
    source->release_decoder(NULL, decoder);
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
    services[0] = anthropic_service();
    services[1] = openai_shaped_service("openai", OPENAI_VECTOR_LIST, forebay_openai_definition_of());
    services[2] = openai_shaped_service("gemini", GEMINI_VECTOR_LIST,
                                        (const forebay_openai_definition *)forebay_gemini_definition_of());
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

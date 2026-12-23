#include "support.h"

#include "cJSON.h"
#include "forebay/anthropic.h"
#include "forebay/responses.h"
#include "json_of.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_allocation.h"
#include "spisor/json_write.h"

/**
 * @file
 * The way a sealed piece of thinking goes: out of a Responses answer, through a conversation an Anthropic client keeps,
 * and back into the next request. It comes back whole however long it is, to the one who sealed it alone, and never
 * reaches the application's own service.
 */

#define SEALED_BYTES (4u * 1024u * 1024u)

static const forebay_anthropic_definition *anthropic(void) {
    return forebay_anthropic_definition_of();
}

static const forebay_responses_definition *responses(void) {
    return forebay_responses_definition_of();
}

static cJSON *parsed(const char *text) {
    return json_of((const uint8_t *)text, strlen(text));
}

/** A text of `length` characters of base64 that repeats nowhere near itself, the caller's to free. */
static char *sealed_text(size_t length) {
    static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *text = spisor_memory_allocate(length + 1);
    uint32_t state = 1;
    for (size_t index = 0; text != NULL && index < length; index++) {
        state = state * 1103515245u + 12345u;
        text[index] = LETTERS[state >> 16 & 63u];
    }
    if (text != NULL) {
        text[length] = '\0';
    }
    return text;
}

/** A Responses answer whose thinking is sealed as `sealed`, as text to free. */
static char *answer_with(const char *sealed) {
    cJSON *answer = parsed("{\"id\":\"r\",\"status\":\"completed\",\"model\":\"m\",\"output\":[]}");
    cJSON *output = cJSON_GetObjectItemCaseSensitive(answer, "output");
    cJSON *thinking = cJSON_CreateObject();
    cJSON *call = cJSON_CreateObject();
    cJSON_AddStringToObject(thinking, "id", "rs_1");
    cJSON_AddStringToObject(thinking, "type", "reasoning");
    cJSON_AddArrayToObject(thinking, "summary");
    cJSON_AddStringToObject(thinking, "encrypted_content", sealed);
    cJSON_AddStringToObject(call, "type", "function_call");
    cJSON_AddStringToObject(call, "call_id", "c");
    cJSON_AddStringToObject(call, "name", "read");
    cJSON_AddStringToObject(call, "arguments", "{}");
    cJSON_AddItemToArray(output, thinking);
    cJSON_AddItemToArray(output, call);
    char *text = spisor_json_stringify(answer);
    cJSON_Delete(answer);
    return text;
}

/** The next request of a client that was answered `reply`, an Anthropic message, as text to free. */
static char *next_request(const forebay_anthropic_body_answer *reply) {
    cJSON *message = json_of(reply->bytes, reply->length);
    cJSON *request = cJSON_CreateObject();
    cJSON *messages = cJSON_AddArrayToObject(request, "messages");
    cJSON *question = cJSON_CreateObject();
    cJSON *said = cJSON_CreateObject();
    cJSON *result = parsed("{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"c\","
                           "\"content\":\"ok\"}]}");
    cJSON_AddStringToObject(request, "model", "m");
    cJSON_AddStringToObject(question, "role", "user");
    cJSON_AddStringToObject(question, "content", "hi");
    cJSON_AddStringToObject(said, "role", "assistant");
    cJSON_AddItemToObject(said, "content", cJSON_DetachItemFromObjectCaseSensitive(message, "content"));
    cJSON_AddItemToArray(messages, question);
    cJSON_AddItemToArray(messages, said);
    cJSON_AddItemToArray(messages, result);
    char *text = spisor_json_stringify(request);
    cJSON_Delete(request);
    cJSON_Delete(message);
    return text;
}

/** The answer of `origin` as the client's next request holds it, its conversation shared with the own service. */
static char *conversation_after(const char *answer, const char *origin) {
    forebay_responses_body_argument read = SPISOR_INIT(forebay_responses_body_argument);
    forebay_responses_response_answer decoded = SPISOR_INIT(forebay_responses_response_answer);
    forebay_anthropic_encode_response_argument write = SPISOR_INIT(forebay_anthropic_encode_response_argument);
    forebay_anthropic_body_answer reply = SPISOR_INIT(forebay_anthropic_body_answer);
    read.bytes = (const uint8_t *)answer;
    read.length = strlen(answer);
    read.origin = origin;
    if (responses()->decode_response(NULL, &read, &decoded, NULL) != SPISOR_OK) {
        support_fail(origin, "its answer was not read");
        return NULL;
    }
    write.response = decoded.response;
    write.shares_conversation = 1;
    int is_written = anthropic()->encode_response(NULL, &write, &reply, NULL) == SPISOR_OK;
    char *request = is_written ? next_request(&reply) : NULL;
    anthropic()->release_body(NULL, &reply);
    responses()->release_response(NULL, &decoded);
    return request;
}

static const char *sealed_in(const cJSON *body) {
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(body, "input")) {
        const char *sealed = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "encrypted_content"));
        if (sealed != NULL) {
            return sealed;
        }
    }
    return NULL;
}

/** Expects the thinking in what `origin` is asked with, `sealed` as it was, or none for NULL. */
static void expect_asked(const char *conversation, const char *origin, const char *sealed) {
    forebay_anthropic_body_argument read = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_request_answer decoded = SPISOR_INIT(forebay_anthropic_request_answer);
    forebay_responses_encode_request_argument write = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    const char *label = origin == NULL ? "no origin" : origin;
    read.bytes = (const uint8_t *)conversation;
    read.length = strlen(conversation);
    read.shares_conversation = 1;
    if (anthropic()->decode_request(NULL, &read, &decoded, NULL) != SPISOR_OK || decoded.request == NULL) {
        support_fail(label, "the conversation was not read");
        return;
    }
    write.request = decoded.request;
    write.origin = origin;
    if (responses()->encode_request(NULL, &write, &body, NULL) != SPISOR_OK) {
        support_fail(label, "the request was not written");
    }
    cJSON *written = json_of(body.bytes, body.length);
    const char *found = sealed_in(written);
    if ((found == NULL) != (sealed == NULL) || (found != NULL && strcmp(found, sealed) != 0) ||
        body.gives_back_thinking != (sealed == NULL ? 0u : 1u)) {
        support_fail(label, "the thinking it is asked with is not the one expected");
    }
    cJSON_Delete(written);
    responses()->release_body(NULL, &body);
    anthropic()->release_request(NULL, &decoded);
}

static void expect_kept_from_own_service(const char *conversation, const char *sealed) {
    forebay_anthropic_body_argument read = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_own_body_answer own = SPISOR_INIT(forebay_anthropic_own_body_answer);
    read.bytes = (const uint8_t *)conversation;
    read.length = strlen(conversation);
    if (anthropic()->own_service_body(NULL, &read, &own, NULL) != SPISOR_OK || !own.is_cut ||
        strstr((const char *)own.bytes, sealed) != NULL || strstr((const char *)own.bytes, "$responses:") != NULL) {
        support_fail("the own service", "is sent another service's thinking");
    }
    anthropic()->release_own_service_body(NULL, &own);
}

static void goes_back_whole_to_the_one_who_sealed_it(size_t length) {
    char *sealed = sealed_text(length);
    char *answer = answer_with(sealed);
    char *conversation = conversation_after(answer, "res/1/large");
    if (conversation != NULL) {
        expect_asked(conversation, "res/1/large", sealed);
        expect_asked(conversation, "res/2/large", NULL);
        expect_asked(conversation, "res/1/other", NULL);
        expect_asked(conversation, "elsewhere/1/large", NULL);
        expect_asked(conversation, NULL, NULL);
        expect_kept_from_own_service(conversation, sealed);
    }
    spisor_memory_release(conversation);
    spisor_memory_release(answer);
    spisor_memory_release(sealed);
}

int main(void) {
    spisor_json_use_library_allocator();
    goes_back_whole_to_the_one_who_sealed_it(200);
    goes_back_whole_to_the_one_who_sealed_it(SEALED_BYTES);
    return support_summary("responses_thinking_test");
}

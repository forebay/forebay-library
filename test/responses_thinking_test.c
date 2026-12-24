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
        (body.last_sealed != 0) != (sealed != NULL)) {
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

/** A conversation of `count` turns, each a question and an answer under sealed thinking named by its number. */
static uint64_t ask_after(size_t count, const uint64_t *refused, size_t refused_count, const char *expected) {
    char signatures[4][128];
    forebay_ir_block blocks[4][2] = {{{0}}};
    forebay_ir_block question = {0};
    forebay_ir_message messages[8] = {{0}};
    char found[8] = "";
    question.kind = FOREBAY_IR_BLOCK_TEXT;
    question.text = "go on";
    for (size_t turn = 0; turn < count; turn++) {
        snprintf(signatures[turn], sizeof signatures[turn], "$responses:{\"origin\":\"o\",\"item\":{\"type\":\"reasoning\","
                 "\"id\":\"rs\",\"summary\":[],\"encrypted_content\":\"S%d\"}}", (int)turn);
        blocks[turn][0].kind = FOREBAY_IR_BLOCK_THINKING;
        blocks[turn][0].text = "";
        blocks[turn][0].signature = signatures[turn];
        blocks[turn][1] = question;
        messages[turn * 2] = (forebay_ir_message){.role = "user", .content = &question, .content_count = 1};
        messages[turn * 2 + 1] = (forebay_ir_message){.role = "assistant", .content = blocks[turn], .content_count = 2};
    }
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_responses_encode_request_argument write = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    request.model = "m";
    request.messages = messages;
    request.message_count = count * 2;
    write.request = &request;
    write.origin = "o";
    write.refused = refused;
    write.refused_count = refused_count;
    if (responses()->encode_request(NULL, &write, &body, NULL) != SPISOR_OK) {
        support_fail(expected, "the request was not written");
        return 0;
    }
    for (size_t turn = 0; turn < count; turn++) {
        char sealed[] = "\"S0\"";
        sealed[2] = (char)('0' + turn);
        if (strstr((const char *)body.bytes, sealed) != NULL) {
            found[strlen(found)] = sealed[2];
        }
    }
    int is_told = body.left_out != NULL && strstr(body.left_out, "refused to read") != NULL;
    if (strcmp(found, expected) != 0 || is_told != (strlen(expected) < count)) {
        support_failf("refused thinking", "gives back %s, not %s, and says %s", found, expected,
                      body.left_out == NULL ? "nothing" : body.left_out);
    }
    uint64_t mark = body.last_sealed;
    responses()->release_body(NULL, &body);
    return mark;
}

/** What was refused stays out of every later turn, and what the model thought since stays in. */
static void only_what_was_refused_is_left_out(void) {
    uint64_t refused[2] = {ask_after(1, NULL, 0, "0"), 0};
    ask_after(1, refused, 1, "");
    ask_after(3, refused, 1, "12");
    refused[1] = ask_after(2, NULL, 0, "01");
    if (refused[0] == 0 || refused[1] == 0 || refused[0] == refused[1]) {
        support_fail("the marks", "do not tell two items apart");
    }
    ask_after(4, refused, 2, "23");
    ask_after(3, refused + 1, 1, "2");
}

/** The assistant's messages of a conversation once the thinking before the first was refused. */
static void a_message_goes_without_the_id_of_thinking_that_is_left_out(void) {
    static const char SEALED_NOTE[] = "$responses:{\"origin\":\"o\",\"item\":{\"type\":\"reasoning\",\"id\":\"rs\","
                                      "\"summary\":[],\"encrypted_content\":\"S0\"}}";
    static const char LATER_NOTE[] = "$responses:{\"origin\":\"o\",\"item\":{\"type\":\"reasoning\",\"id\":\"rs\","
                                     "\"summary\":[],\"encrypted_content\":\"S1\"}}";
    static const char FIRST[] = "$responses:{\"origin\":\"o\",\"item\":{\"type\":\"message\",\"id\":\"m1\","
                                "\"phase\":\"commentary\"}}";
    static const char SECOND[] = "$responses:{\"origin\":\"o\",\"item\":{\"type\":\"message\",\"id\":\"m2\","
                                 "\"phase\":\"final_answer\"}}";
    static const char EXPECTED[] =
        "\"input\":[{\"type\":\"message\",\"role\":\"assistant\",\"phase\":\"commentary\",\"content\":\"one\"},"
        "{\"type\":\"message\",\"role\":\"assistant\",\"phase\":\"commentary\",\"content\":\"two\"},"
        "{\"id\":\"rs\",\"type\":\"reasoning\"";
    const forebay_ir_block blocks[] = {
        {.kind = FOREBAY_IR_BLOCK_THINKING, .text = "", .signature = SEALED_NOTE},
        {.kind = FOREBAY_IR_BLOCK_THINKING, .text = "", .signature = FIRST},
        {.kind = FOREBAY_IR_BLOCK_TEXT, .text = "one"},
        {.kind = FOREBAY_IR_BLOCK_TEXT, .text = "two"},
        {.kind = FOREBAY_IR_BLOCK_THINKING, .text = "", .signature = LATER_NOTE},
        {.kind = FOREBAY_IR_BLOCK_THINKING, .text = "", .signature = SECOND},
        {.kind = FOREBAY_IR_BLOCK_TEXT, .text = "three"},
    };
    const uint64_t refused[] = {ask_after(1, NULL, 0, "0")};
    const forebay_ir_message message = {.role = "assistant", .content = blocks, .content_count = 7};
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_responses_encode_request_argument write = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    request.model = "m";
    request.messages = &message;
    request.message_count = 1;
    write.request = &request;
    write.origin = "o";
    write.refused = refused;
    write.refused_count = 1;
    if (responses()->encode_request(NULL, &write, &body, NULL) != SPISOR_OK ||
        strstr((const char *)body.bytes, EXPECTED) == NULL || strstr((const char *)body.bytes, "\"m2\"") == NULL) {
        support_failf("a message without its thinking", "is sent as %s",
                      body.bytes == NULL ? "nothing" : (const char *)body.bytes);
    }
    responses()->release_body(NULL, &body);
}

/** A model whose sampling the user knows it takes is asked for it beside any effort. */
static void sampling_is_written_for_a_model_that_takes_it(void) {
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    forebay_responses_encode_request_argument write = SPISOR_INIT(forebay_responses_encode_request_argument);
    forebay_responses_body_answer body = SPISOR_INIT(forebay_responses_body_answer);
    request.model = "m";
    request.effort = "high";
    request.has_temperature = 1;
    request.temperature = 0.5;
    write.request = &request;
    write.takes_sampling = 1;
    if (responses()->encode_request(NULL, &write, &body, NULL) != SPISOR_OK || body.left_out != NULL ||
        strstr((const char *)body.bytes, "\"temperature\":0.5") == NULL) {
        support_fail("a model that takes sampling", "is not asked for it");
    }
    responses()->release_body(NULL, &body);
}

int main(void) {
    spisor_json_use_library_allocator();
    goes_back_whole_to_the_one_who_sealed_it(200);
    goes_back_whole_to_the_one_who_sealed_it(SEALED_BYTES);
    only_what_was_refused_is_left_out();
    a_message_goes_without_the_id_of_thinking_that_is_left_out();
    sampling_is_written_for_a_model_that_takes_it();
    return support_summary("responses_thinking_test");
}

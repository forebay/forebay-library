#include "support.h"

#include "allocation_failure.h"
#include "forebay/anthropic.h"
#include "json_of.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * One conversation between the application's own service and other providers: what of it that service is sent, byte for
 * byte, and what of its answers a provider is. The first is the one place where a prompt is changed, so most cases here
 * are bodies that only look as if something had to go.
 */

#define CHECK(condition)                                                 \
    do {                                                                 \
        if (!(condition)) {                                              \
            support_failf("line", "%d: %s", __LINE__, #condition);       \
        }                                                                \
    } while (0)

#define USER "{\"role\":\"user\",\"content\":\"hi\"}"
#define SAID "{\"type\":\"text\",\"text\":\"so\"}"
#define TOLD_AS(sign_in, end)                                                                                                  \
    "{\"type\":\"text\",\"text\":\"forebay: Your own login was refused, so another model answers until you sign in again: " sign_in end \
    "\"}"
#define TOLD TOLD_AS("type /login.", "\\n\\n")
#define KEY_TOLD_AS(model, end) \
    "{\"type\":\"text\",\"text\":\"forebay: The key for " model " was refused, so another one answers until you change it." end "\"}"
#define KEY_TOLD KEY_TOLD_AS("groq/fast", "\\n\\n")
#define CHANGED_TOLD_AS(end)                                                                                                     \
    "{\"type\":\"text\",\"text\":\"forebay: The provider of a model changed: beta answers fast-1.5 now, which alpha answered before. " \
    "Put the model in a slot of the model map to keep it at one." end "\"}"
#define UNSURE_TOLD_AS(end)                                                                                                      \
    "{\"type\":\"text\",\"text\":\"forebay: Another provider may offer this model too: alpha answers fast-1.5, and asking for "       \
    "alpha:fast-1.5 keeps it there. One provider has not said which models it serves." end "\"}"
#define WINDOW_TOLD \
    "{\"type\":\"text\",\"text\":\"forebay: This window was opened without your Claude login. Open a new one to use it; until then groq/fast answers.\\n\\n\"}"
#define STRANGER_TOLD \
    "{\"type\":\"text\",\"text\":\"forebay: Another program asked this window's proxy for something without its address and was refused.\\n\\n\"}"
#define SIGNED "{\"type\":\"thinking\",\"thinking\":\"own\",\"signature\":\"EqQB\"}"
#define UNSIGNED "{\"type\":\"thinking\",\"thinking\":\"other\"}"
#define EMPTY "{\"type\":\"thinking\",\"thinking\":\"other\",\"signature\":\"\"}"
#define MARKED "{\"type\":\"thinking\",\"thinking\":\"other\",\"signature\":\"forebay:c2ln\"}"
#define MARKED_DATA "{\"type\":\"redacted_thinking\",\"data\":\"forebay:c2ln\"}"
#define SIGNED_DATA "{\"type\":\"redacted_thinking\",\"data\":\"EqQB\"}"
#define ASSISTANT(blocks) "{\"role\":\"assistant\",\"content\":[" blocks "]}"
#define BODY(messages) "{\"model\":\"m\",\"messages\":[" messages "],\"stream\":true}"

static const forebay_anthropic_definition *anthropic(void) {
    return (const forebay_anthropic_definition *)forebay_anthropic_definition_of();
}

static void expect_bytes(const uint8_t *body, size_t length, const char *expected, const char *label) {
    forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_own_body_answer answer = SPISOR_INIT(forebay_anthropic_own_body_answer);
    argument.bytes = body;
    argument.length = length;
    spisor_status status = anthropic()->own_service_body(NULL, &argument, &answer, NULL);
    if (status != SPISOR_OK) {
        support_failf(label, "status %d", (int)status);
    } else if (expected == NULL && answer.is_cut) {
        support_failf(label, "cut to %.*s", (int)answer.length, (const char *)answer.bytes);
    } else if (expected != NULL && (!answer.is_cut || answer.length != strlen(expected) ||
                                    memcmp(answer.bytes, expected, answer.length) != 0)) {
        support_failf(label, "expected %s\n  got      %.*s", expected, (int)answer.length,
                      answer.is_cut ? (const char *)answer.bytes : "");
    }
    anthropic()->release_own_service_body(NULL, &answer);
}

static void expect_cut(const char *body, const char *expected, const char *label) {
    expect_bytes((const uint8_t *)body, strlen(body), expected, label);
}

static void expect_kept(const char *body, const char *label) {
    expect_cut(body, NULL, label);
}

static void foreign_thinking_goes_and_every_other_byte_stays(void) {
    expect_cut(BODY(USER "," ASSISTANT(UNSIGNED "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "first, unsigned");
    expect_cut(BODY(USER "," ASSISTANT(SAID "," EMPTY) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "last, empty");
    expect_cut(BODY(USER "," ASSISTANT(SAID "," MARKED "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID "," SAID) "," USER),
               "between, marked");
    expect_cut(BODY(USER "," ASSISTANT(TOLD "," MARKED "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line for the user");
    expect_cut(BODY(USER "," ASSISTANT(TOLD_AS("run app.exe login.", "") "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER),
               "the line with another way to sign in, its end taken off by the client");
    expect_cut(BODY(USER "," ASSISTANT(KEY_TOLD "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line of a refused key");
    expect_cut(BODY(USER "," ASSISTANT(CHANGED_TOLD_AS("\\n\\n") "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line of another provider");
    expect_cut(BODY(USER "," ASSISTANT(UNSURE_TOLD_AS("\\n\\n") "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line of an unsure provider");
    expect_cut(BODY(USER "," ASSISTANT(WINDOW_TOLD "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line of a window without the login");
    expect_cut(BODY(USER "," ASSISTANT(STRANGER_TOLD "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "the line of a program turned away");
    expect_cut(BODY(USER "," ASSISTANT(MARKED "," MARKED_DATA "," UNSIGNED "," SAID "," EMPTY "," MARKED) "," USER),
               BODY(USER "," ASSISTANT(SAID) "," USER), "several at both ends");
    expect_cut(BODY(USER "," ASSISTANT(SIGNED "," SAID) "," USER "," ASSISTANT(MARKED "," SAID) "," USER),
               BODY(USER "," ASSISTANT(SIGNED "," SAID) "," USER "," ASSISTANT(SAID) "," USER), "beside the service's own");
    expect_cut("{ \"messages\" : [ " USER " , { \"content\" : [ " MARKED " ,\n\t" SAID "\r\n] , \"role\" : \"assistant\" } ] , \"n\" : 1e400 }",
               "{ \"messages\" : [ " USER " , { \"content\" : [ " SAID "\r\n] , \"role\" : \"assistant\" } ] , \"n\" : 1e400 }",
               "with space of every kind, members in another order and a number no double holds");
}

static void a_message_of_nothing_else_goes_whole(void) {
    expect_cut(BODY(USER "," ASSISTANT(MARKED) "," USER), BODY(USER "," USER), "in the middle");
    expect_cut(BODY(USER "," ASSISTANT(MARKED) "," ASSISTANT(UNSIGNED) "," ASSISTANT(EMPTY "," SAID) "," USER),
               BODY(USER "," ASSISTANT(SAID) "," USER), "two before one that keeps something");
    expect_cut(BODY(USER "," ASSISTANT(MARKED "," MARKED)), BODY(USER), "at the end");
    expect_kept(BODY(ASSISTANT(MARKED)), "the only one");
}

static void what_only_looks_foreign_stays(void) {
    expect_kept(BODY(USER "," ASSISTANT(SIGNED "," SIGNED_DATA "," SAID) "," USER), "the service's own");
    expect_kept(BODY("{\"role\":\"user\",\"content\":[" UNSIGNED "," TOLD "]}"), "a user's message");
    expect_kept(BODY(ASSISTANT("{\"type\":\"text\",\"text\":\"It says: forebay: Your own login was refused\"}")), "a model that quotes the line");
    expect_kept(BODY(ASSISTANT("{\"type\":\"text\",\"text\":\"{\\\"type\\\":\\\"thinking\\\",\\\"thinking\\\":\\\"x\\\"}\"}")),
                "its JSON inside a text");
    expect_kept(BODY(ASSISTANT("{\"type\":\"text\",\"text\":\"\\\\\"},{\"type\":\"text\",\"text\":\"\\\"signature\\\":\\\"forebay:\"}")),
                "escapes at a text's end");
    expect_kept(BODY(ASSISTANT("{\"type\":\"tool_use\",\"id\":\"t\",\"name\":\"n\",\"input\":{\"content\":[" UNSIGNED "],\"messages\":[" ASSISTANT(MARKED) "]}}")),
                "in a tool's input");
    expect_kept(BODY("{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"t\",\"content\":[" UNSIGNED "," ASSISTANT(MARKED) "]}]}"),
                "in a tool's result");
    expect_kept(BODY(ASSISTANT("{\"type\":\"tool_result\",\"content\":[" MARKED "]}")), "in a result the assistant holds");
    expect_kept("{\"system\":[" MARKED "],\"tools\":[{\"messages\":[" ASSISTANT(MARKED) "]}],\"messages\":[" USER "]}", "outside the messages");
    expect_kept(BODY(ASSISTANT("{\"type\":\"thinking\",\"thinking\":\"x\",\"signature\":\"forebay\"}")), "a signature that is no mark");
    expect_kept(BODY(ASSISTANT("{\"type\":\"thinking\",\"thinking\":\"x\",\"signature\":7}")), "a signature that is no text");
    expect_kept(BODY(ASSISTANT("{\"type\":\"thinking\",\"thinking\":\"x\",\"signature\":\"\\u0066orebay:\"}")), "a mark with an escape");
    expect_kept(BODY(ASSISTANT("{\"type\":\"redacted_thinking\"}")), "redacted thinking without data");
    expect_kept(BODY(ASSISTANT("{\"type\":\"th\\u0069nking\",\"thinking\":\"x\"}") "," USER), "a type with an escape");
    expect_kept(BODY("{\"role\":\"assistant\",\"content\":\"" "thinking" "\"}"), "content that is a text");
    expect_kept(BODY(ASSISTANT("null,7,\"thinking\",[" UNSIGNED "]")), "elements that are no blocks");
    expect_kept("{\"messages\":{\"role\":\"assistant\",\"content\":[" MARKED "]}}", "messages that are no list");
}

static void a_body_not_read_for_sure_stays_whole(void) {
    static const uint8_t compressed[] = {0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xab, 0x56, 0x00};
    const char *foreign = USER "," ASSISTANT(MARKED "," SAID);
    char body[1024];
    expect_kept("", "nothing");
    expect_bytes(NULL, 0, NULL, "no bytes");
    expect_bytes(compressed, sizeof compressed, NULL, "a compressed body");
    expect_kept("[" BODY(USER "," ASSISTANT(MARKED "," SAID)) "]", "a list");
    expect_kept(BODY(USER "," ASSISTANT(MARKED "," SAID)) " x", "something after it");
    expect_kept(BODY(USER "," ASSISTANT(MARKED "," SAID)) "{}", "a second one after it");
    static const char *const broken[] = {"{\"messages\":[%s]", "{\"messages\":[%s,]}", "{\"messages\":[%s],}", "{\"messages\":[%s],\"a\":01}",
                                         "{\"messages\":[%s],\"a\":tru}", "{\"messages\":[%s],\"a\":\"\\x\"}", "{\"messages\":[%s],\"a\":\"\n\"}",
                                         "{\"messages\":[%s],a:1}", "{\"messages\":[%s],\"a\":'b'}", "{\"messages\":[%s],\"a\":\"\\u12\"}",
                                         "{\"messages\":[%s],\"a\":.5}", "{\"messages\":[%s],\"a\":1.}", "{\"messages\":[%s],\"a\":\"open}"};
    for (size_t index = 0; index < sizeof broken / sizeof broken[0]; index++) {
        snprintf(body, sizeof body, broken[index], foreign);
        expect_kept(body, broken[index]);
    }
    expect_kept("{\"messages\":[" USER "],\"messages\":[" USER "," ASSISTANT(MARKED "," SAID) "]}", "messages twice");
    expect_kept("{\"messages\":[" USER "," ASSISTANT(MARKED "," SAID) "],\"mess\\u0061ges\":[" USER "]}", "messages again with an escape");
    expect_kept(BODY(USER "," "{\"role\":\"user\",\"content\":[" MARKED "," SAID "],\"role\":\"assistant\"}"), "a role twice");
    expect_kept(BODY(USER "," ASSISTANT(MARKED "," SAID) "," ASSISTANT("{\"type\":\"thinking\",\"signature\":\"\",\"signature\":\"EqQB\"}")),
                "a signature twice, anywhere");
}

static char *repeated(const char *start, const char *part, size_t times, const char *end) {
    size_t length = strlen(part);
    char *text = malloc(strlen(start) + length * times + strlen(end) + 1);
    char *at = text + strlen(start);
    strcpy(text, start);
    for (size_t index = 0; index < times; index++, at += length) {
        memcpy(at, part, length);
    }
    strcpy(at, end);
    return text;
}

static void a_deep_or_a_large_body_is_read_through(void) {
    char *deep = repeated("{\"messages\":[" USER "," ASSISTANT(MARKED "," SAID) "],\"a\":", "[", 5000000, "");
    expect_kept(deep, "five million lists deep, never closed");
    free(deep);
    char *large = repeated("{\"messages\":[" USER, "," ASSISTANT(MARKED "," SAID) "," USER, 250000, "]}");
    char *expected = repeated("{\"messages\":[" USER, "," ASSISTANT(SAID) "," USER, 250000, "]}");
    expect_cut(large, expected, "forty megabytes");
    free(expected);
    free(large);
}

/** expect_handed_on for the request of a client that says whether its conversation may also go to the own service. */
static void expect_handed_on_as(uint32_t is_shared, const char *body, size_t expected, size_t blocks, const char *label) {
    forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_request_answer read = SPISOR_INIT(forebay_anthropic_request_answer);
    argument.bytes = (const uint8_t *)body;
    argument.length = strlen(body);
    argument.shares_conversation = is_shared;
    if (anthropic()->decode_request(NULL, &argument, &read, NULL) != SPISOR_OK || read.request == NULL) {
        support_fail(label, "not read");
    } else {
        size_t held = 0;
        for (size_t index = read.request->message_count; index > 0; index--) {
            const forebay_ir_message *message = &read.request->messages[index - 1];
            held = strcmp(message->role, "assistant") == 0 ? message->content_count : held;
        }
        if (read.request->message_count != expected || held != blocks) {
            support_failf(label, "%d messages and %d blocks", (int)read.request->message_count, (int)held);
        }
    }
    anthropic()->release_request(NULL, &read);
}

/** Expects the conversation a provider is handed to hold as many messages as `expected`, of which the first of the assistant has `blocks`. */
static void expect_handed_on(const char *body, size_t expected, size_t blocks, const char *label) {
    expect_handed_on_as(1, body, expected, blocks, label);
}

static void the_line_reaches_no_provider_of_a_conversation_that_is_not_shared(void) {
    expect_handed_on_as(0, BODY(USER "," ASSISTANT(CHANGED_TOLD_AS("\\n\\n") "," SAID) "," USER), 3, 1, "the line before an answer");
    expect_handed_on_as(0, BODY(USER "," ASSISTANT(UNSURE_TOLD_AS("\\n\\n")) "," USER), 2, 0, "the line alone");
    expect_handed_on_as(0, BODY(USER "," ASSISTANT(SIGNED "," SAID) "," USER), 3, 2, "a thinking block and no line");
}

static void a_provider_is_handed_no_message_the_cut_emptied(void) {
    expect_handed_on(BODY(USER "," ASSISTANT(TOLD) "," USER), 2, 0, "the line alone, its answer broken off");
    expect_handed_on(BODY(USER "," ASSISTANT(TOLD) "," ASSISTANT(SIGNED) "," USER "," ASSISTANT(SAID)), 3, 1, "two in a row, the service's thinking alone");
    expect_handed_on(BODY(USER "," ASSISTANT(TOLD "," SAID) "," USER), 3, 1, "the line before an answer");
    expect_handed_on(BODY(USER "," ASSISTANT(KEY_TOLD "," SAID) "," USER), 3, 1, "the line of a refused key before an answer");
    expect_handed_on(BODY(USER "," ASSISTANT(CHANGED_TOLD_AS("\\n\\n") "," SAID) "," USER), 3, 1, "the line of another provider before an answer");
    expect_handed_on(BODY(USER "," ASSISTANT(UNSURE_TOLD_AS("\\n\\n") "," SAID) "," USER), 3, 1, "the line of an unsure provider before an answer");
    expect_handed_on(BODY(USER "," ASSISTANT("") "," USER), 3, 0, "one the client sent empty");
}

/** A model's answer that begins as the line does, or holds all of it, is no line for the user. */
static void an_answer_that_only_begins_as_the_line_stays(void) {
    static const char *const BODIES[] = {
        BODY(USER "," ASSISTANT("{\"type\":\"text\",\"text\":\"forebay: Your own login was refused is what forebay writes.\"}") "," USER),
        BODY(USER "," ASSISTANT(TOLD_AS("type /login.", " That is what forebay writes.")) "," USER),
        BODY(USER "," ASSISTANT(TOLD_AS("type /login.", "\\n\\nThat is what forebay writes.")) "," USER),
        BODY(USER "," ASSISTANT(TOLD_AS("", "")) "," USER),
        BODY(USER "," ASSISTANT(TOLD_AS("type /login", "")) "," USER),
        BODY(USER "," ASSISTANT(KEY_TOLD_AS("groq/fast", " That is what forebay writes.")) "," USER),
        BODY(USER "," ASSISTANT(KEY_TOLD_AS("", "")) "," USER),
        BODY(USER "," ASSISTANT(CHANGED_TOLD_AS(" That is what forebay writes.")) "," USER),
        BODY(USER "," ASSISTANT(UNSURE_TOLD_AS(" That is what forebay writes.")) "," USER),
        BODY(USER "," ASSISTANT("{\"type\":\"text\",\"text\":\"forebay: The key for groq/fast was refused\"}") "," USER),
    };
    for (size_t index = 0; index < sizeof BODIES / sizeof *BODIES; index++) {
        expect_kept(BODIES[index], "to the own service");
        expect_handed_on(BODIES[index], 3, 1, "to a provider");
    }
}

/** A response of a provider as the client gets it, then as decode_request and own_service_body give it on. */
static void a_providers_answer_goes_out_marked_and_comes_back_as_it_was(void) {
    static const char *const REQUEST =
        "{\"model\":\"m\",\"messages\":[{\"role\":\"assistant\",\"content\":[" TOLD "," SIGNED "," SIGNED_DATA "," MARKED "," UNSIGNED "," MARKED_DATA
        ",{\"type\":\"tool_use\",\"id\":\"forebay-66756e6374696f6e732e42617368\",\"name\":\"Bash\",\"input\":{}},"
        "{\"type\":\"tool_use\",\"id\":\"toolu_01\",\"name\":\"Bash\",\"input\":{}},{\"type\":\"tool_use\",\"id\":\"forebay-xyz\",\"name\":\"n\",\"input\":{}}]},"
        "{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"forebay-66756e6374696f6e732e42617368\",\"content\":\"ok\"}]}]}";
    forebay_anthropic_body_argument body = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_request_answer read = SPISOR_INIT(forebay_anthropic_request_answer);
    body.bytes = (const uint8_t *)REQUEST;
    body.length = strlen(REQUEST);
    body.shares_conversation = 1;
    CHECK(anthropic()->decode_request(NULL, &body, &read, NULL) == SPISOR_OK && read.request != NULL);
    const forebay_ir_message *said = &read.request->messages[0];
    CHECK(said->content_count == 6);
    CHECK(strcmp(said->content[0].signature, "c2ln") == 0 && said->content[1].signature == NULL);
    CHECK(strcmp(said->content[3].id, "functions.Bash") == 0 && strcmp(said->content[4].id, "toolu_01") == 0);
    CHECK(strcmp(said->content[5].id, "forebay-xyz") == 0);
    CHECK(strcmp(read.request->messages[1].content[0].tool_use_id, "functions.Bash") == 0);

    forebay_ir_response response = SPISOR_INIT(forebay_ir_response);
    response.id = "r";
    response.model = "m";
    response.stop_reason = "end_turn";
    response.content = said->content;
    response.content_count = said->content_count;
    forebay_anthropic_encode_response_argument written = SPISOR_INIT(forebay_anthropic_encode_response_argument);
    forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
    written.response = &response;
    written.shares_conversation = 1;
    CHECK(anthropic()->encode_response(NULL, &written, &answer, NULL) == SPISOR_OK);
    const char *text = (const char *)answer.bytes;
    CHECK(text != NULL && strstr(text, "\"signature\":\"forebay:c2ln\"") != NULL && strstr(text, "\"data\":\"forebay:c2ln\"") != NULL);
    CHECK(text != NULL && strstr(text, "\"id\":\"forebay-66756e6374696f6e732e42617368\"") != NULL &&
          strstr(text, "\"id\":\"toolu_01\"") != NULL && strstr(text, "\"id\":\"forebay-666f72656261792d78797a\"") != NULL);
    anthropic()->release_body(NULL, &answer);
    written.shares_conversation = 0;
    CHECK(anthropic()->encode_response(NULL, &written, &answer, NULL) == SPISOR_OK);
    CHECK(answer.bytes != NULL && strstr((const char *)answer.bytes, "forebay:") == NULL);
    anthropic()->release_body(NULL, &answer);
    anthropic()->release_request(NULL, &read);
}

static void a_stream_is_marked_as_a_whole_answer_is(void) {
    forebay_ir_event events[2] = {{0}, {0}};
    forebay_anthropic_stream_encoder *encoder = NULL;
    forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
    forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
    events[0].kind = FOREBAY_IR_EVENT_CONTENT_BLOCK_START;
    events[0].block_kind = FOREBAY_IR_BLOCK_TOOL_USE;
    events[0].tool_use_id = "a:0";
    events[0].tool_name = "n";
    events[1].kind = FOREBAY_IR_EVENT_THINKING_SIGNATURE;
    events[1].signature = "c2ln";
    CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
    argument.encoder = encoder;
    argument.events = events;
    argument.event_count = 2;
    argument.shares_conversation = 1;
    CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
    const char *text = (const char *)answer.bytes;
    CHECK(text != NULL && strstr(text, "\"id\":\"forebay-613a30\"") != NULL && strstr(text, "\"signature\":\"forebay:c2ln\"") != NULL);
    anthropic()->release_body(NULL, &answer);
    anthropic()->release_stream_encoder(NULL, encoder);
}

static void expect_models(const char *body, const char *expected, const char *label) {
    forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_prompt_models_answer answer = SPISOR_INIT(forebay_anthropic_prompt_models_answer);
    char listed[256] = "";
    argument.bytes = (const uint8_t *)body;
    argument.length = strlen(body);
    CHECK(anthropic()->prompt_models(NULL, &argument, &answer, NULL) == SPISOR_OK);
    for (size_t index = 0; index < answer.model_count; index++) {
        strcat(strcat(listed, answer.models[index]), ";");
    }
    if (strcmp(listed, expected) != 0) {
        support_failf(label, "expected %s, got %s", expected, listed);
    }
    anthropic()->release_prompt_models(NULL, &answer);
}

static void a_prompt_names_its_models(void) {
    expect_models("{\"requests\":[{\"params\":{\"model\":\"a\"}},{\"params\":{\"model\":\"b\"}},{\"params\":{\"model\":\"a\"}}]}", "a;b;", "a batch");
    expect_models("{\"model\":\"a\",\"prompt\":\"x\"}", "a;", "one prompt");
    expect_models("{\"requests\":[{\"params\":{\"model\":\"a\"}},{\"params\":{}}]}", "", "one request without a model");
    expect_models("{\"requests\":[],\"model\":\"a\"}", "", "an empty batch");
    expect_models("{\"prompt\":\"x\"}", "", "no model");
    expect_models("model", "", "no JSON");
    expect_models("", "", "nothing");
}

/** Every allocation of a cut fails in turn: the answer is then out of memory and empty, and nothing is left. */
static void a_cut_without_memory_says_so(void) {
    const char *body = BODY(USER "," ASSISTANT(MARKED "," SAID) "," USER);
    for (uint64_t attempt = 1;; attempt++) {
        forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
        forebay_anthropic_own_body_answer answer = SPISOR_INIT(forebay_anthropic_own_body_answer);
        argument.bytes = (const uint8_t *)body;
        argument.length = strlen(body);
        int64_t before = spisor_memory_live_blocks();
        spisor_memory_fail_at(attempt);
        spisor_status status = anthropic()->own_service_body(NULL, &argument, &answer, NULL);
        int has_failed = spisor_memory_failed();
        spisor_memory_fail_at(0);
        CHECK(has_failed ? status == SPISOR_OUT_OF_MEMORY && !answer.is_cut : status == SPISOR_OK && answer.is_cut);
        anthropic()->release_own_service_body(NULL, &answer);
        CHECK(spisor_memory_live_blocks() == before);
        if (!has_failed || support_failures > 0) {
            break;
        }
    }
}

int main(void) {
    spisor_json_use_library_allocator();
    foreign_thinking_goes_and_every_other_byte_stays();
    a_message_of_nothing_else_goes_whole();
    what_only_looks_foreign_stays();
    a_body_not_read_for_sure_stays_whole();
    a_deep_or_a_large_body_is_read_through();
    a_provider_is_handed_no_message_the_cut_emptied();
    the_line_reaches_no_provider_of_a_conversation_that_is_not_shared();
    an_answer_that_only_begins_as_the_line_stays();
    a_providers_answer_goes_out_marked_and_comes_back_as_it_was();
    a_stream_is_marked_as_a_whole_answer_is();
    a_prompt_names_its_models();
    a_cut_without_memory_says_so();
    return support_summary("anthropic_shared_test");
}

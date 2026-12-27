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
#define BARE "{\"type\":\"thinking\",\"thinking\":\"other\",\"signature\":\"forebay:\"}"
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
    expect_cut(BODY(USER "," ASSISTANT(BARE "," SAID) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "first, a mark alone");
    expect_cut(BODY(USER "," ASSISTANT(SAID "," BARE) "," USER), BODY(USER "," ASSISTANT(SAID) "," USER), "last, a mark alone");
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
    expect_cut(BODY(USER "," ASSISTANT(MARKED "," MARKED_DATA "," BARE "," SAID "," BARE "," MARKED) "," USER),
               BODY(USER "," ASSISTANT(SAID) "," USER), "several at both ends");
    expect_cut(BODY(USER "," ASSISTANT(SIGNED "," SAID) "," USER "," ASSISTANT(MARKED "," SAID) "," USER),
               BODY(USER "," ASSISTANT(SIGNED "," SAID) "," USER "," ASSISTANT(SAID) "," USER), "beside the service's own");
    expect_cut("{ \"messages\" : [ " USER " , { \"content\" : [ " MARKED " ,\n\t" SAID "\r\n] , \"role\" : \"assistant\" } ] , \"n\" : 1e400 }",
               "{ \"messages\" : [ " USER " , { \"content\" : [ " SAID "\r\n] , \"role\" : \"assistant\" } ] , \"n\" : 1e400 }",
               "with space of every kind, members in another order and a number no double holds");
}

static void a_message_of_nothing_else_goes_whole(void) {
    expect_cut(BODY(USER "," ASSISTANT(MARKED) "," USER), BODY(USER "," USER), "in the middle");
    expect_cut(BODY(USER "," ASSISTANT(MARKED) "," ASSISTANT(BARE) "," ASSISTANT(BARE "," SAID) "," USER),
               BODY(USER "," ASSISTANT(SAID) "," USER), "two before one that keeps something");
    expect_cut(BODY(USER "," ASSISTANT(MARKED "," MARKED)), BODY(USER), "at the end");
    expect_kept(BODY(ASSISTANT(MARKED)), "the only one");
}

static void what_only_looks_foreign_stays(void) {
    expect_kept(BODY(USER "," ASSISTANT(SIGNED "," SIGNED_DATA "," SAID) "," USER), "the service's own");
    expect_kept(BODY(USER "," ASSISTANT(UNSIGNED "," EMPTY "," SAID) "," USER), "thinking nobody signed or marked, as of a service that signs none");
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
    expect_kept(BODY(ASSISTANT("null,7,\"thinking\",[" MARKED "]")), "elements that are no blocks");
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
    forebay_ir_event events[3] = {{0}, {0}, {0}};
    forebay_anthropic_stream_encoder *encoder = NULL;
    forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
    forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
    events[0].kind = FOREBAY_IR_EVENT_CONTENT_BLOCK_START;
    events[0].block_kind = FOREBAY_IR_BLOCK_TOOL_USE;
    events[0].tool_use_id = "a:0";
    events[0].tool_name = "n";
    events[1].kind = FOREBAY_IR_EVENT_CONTENT_BLOCK_START;
    events[1].block_kind = FOREBAY_IR_BLOCK_THINKING;
    events[1].index = 1;
    events[2].kind = FOREBAY_IR_EVENT_THINKING_SIGNATURE;
    events[2].index = 1;
    events[2].signature = "c2ln";
    CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
    argument.encoder = encoder;
    argument.events = events;
    argument.event_count = 3;
    argument.shares_conversation = 1;
    CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
    const char *text = (const char *)answer.bytes;
    CHECK(text != NULL && strstr(text, "\"id\":\"forebay-613a30\"") != NULL && strstr(text, "\"signature\":\"forebay:c2ln\"") != NULL);
    anthropic()->release_body(NULL, &answer);
    anthropic()->release_stream_encoder(NULL, encoder);
}

/** The one thinking block of an answer as the client gets it, then as own_service_body and decode_request take it on. */
static void expect_thinking_known_as_ours(const char *block, const char *label) {
    char body[1024];
    forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_request_answer read = SPISOR_INIT(forebay_anthropic_request_answer);
    snprintf(body, sizeof body, BODY(USER "," ASSISTANT("%s," SAID) "," USER), block);
    expect_cut(body, BODY(USER "," ASSISTANT(SAID) "," USER), label);
    argument.bytes = (const uint8_t *)body;
    argument.length = strlen(body);
    argument.shares_conversation = 1;
    CHECK(anthropic()->decode_request(NULL, &argument, &read, NULL) == SPISOR_OK && read.request != NULL);
    const forebay_ir_block *thinking = &read.request->messages[1].content[0];
    if (thinking->kind != FOREBAY_IR_BLOCK_THINKING || strcmp(thinking->text, "other") != 0 || thinking->signature == NULL ||
        thinking->signature[0] != '\0') {
        support_failf(label, "handed back as %s signed %s", thinking->text, thinking->signature == NULL ? "(none)" : thinking->signature);
    }
    anthropic()->release_request(NULL, &read);
}

/** Without the mark nobody could tell it from the thinking of a service that signs none. */
static void a_providers_unsigned_thinking_goes_out_marked(void) {
    static const char *const SIGNATURES[] = {NULL, ""};
    for (size_t index = 0; index < 2; index++) {
        forebay_ir_block thinking = {0};
        forebay_ir_response response = SPISOR_INIT(forebay_ir_response);
        forebay_anthropic_encode_response_argument written = SPISOR_INIT(forebay_anthropic_encode_response_argument);
        forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
        thinking.kind = FOREBAY_IR_BLOCK_THINKING;
        thinking.text = "other";
        thinking.signature = SIGNATURES[index];
        response.id = "r";
        response.model = "m";
        response.stop_reason = "end_turn";
        response.content = &thinking;
        response.content_count = 1;
        written.response = &response;
        written.shares_conversation = 1;
        CHECK(anthropic()->encode_response(NULL, &written, &answer, NULL) == SPISOR_OK);
        if (answer.bytes == NULL || strstr((const char *)answer.bytes, BARE) == NULL) {
            support_failf("a whole answer", "%s", answer.bytes == NULL ? "" : (const char *)answer.bytes);
        }
        anthropic()->release_body(NULL, &answer);
        written.shares_conversation = 0;
        CHECK(anthropic()->encode_response(NULL, &written, &answer, NULL) == SPISOR_OK);
        CHECK(answer.bytes != NULL && strstr((const char *)answer.bytes, "forebay:") == NULL);
        anthropic()->release_body(NULL, &answer);
    }
    expect_thinking_known_as_ours(BARE, "unsigned thinking");
}

#define SIGNATURE_FRAME(index, signature) \
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":" index ",\"delta\":{\"type\":\"signature_delta\",\"signature\":\"" signature "\"}}\n\n"
#define STOP_FRAME(index) "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":" index "}\n\n"

static forebay_ir_event event_at(uint32_t kind, uint64_t index) {
    forebay_ir_event event = {0};
    event.kind = kind;
    event.index = index;
    event.block_kind = FOREBAY_IR_BLOCK_THINKING;
    return event;
}

static forebay_ir_event signature_at(uint64_t index, const char *signature) {
    forebay_ir_event event = event_at(FOREBAY_IR_EVENT_THINKING_SIGNATURE, index);
    event.signature = signature;
    return event;
}

/** The frames of the events from their first signature or stop on, `at_once` or each in a call of its own. */
static void expect_frames(const forebay_ir_event *events, size_t count, int at_once, uint32_t is_shared, const char *expected, const char *label) {
    char frames[4096] = "";
    forebay_anthropic_stream_encoder *encoder = NULL;
    CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
    for (size_t index = 0; index < count; index += at_once ? count : 1) {
        forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
        forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
        argument.encoder = encoder;
        argument.events = &events[index];
        argument.event_count = at_once ? count : 1;
        argument.shares_conversation = is_shared;
        CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
        strcat(frames, answer.bytes == NULL ? "" : (const char *)answer.bytes);
        anthropic()->release_body(NULL, &answer);
    }
    const char *delta = strstr(frames, "event: content_block_delta");
    const char *stop = strstr(frames, "event: content_block_stop");
    const char *told = delta != NULL && (stop == NULL || delta < stop) ? delta : stop;
    if (told == NULL || strcmp(told, expected) != 0) {
        support_failf(label, "\n  expected %s\n  got      %s", expected, frames);
    }
    anthropic()->release_stream_encoder(NULL, encoder);
}

/** @implNote A client may set a signature to each it is told, or join them, so a block is told one alone. */
static void a_streams_unsigned_thinking_is_marked_as_it_ends(void) {
    const forebay_ir_event start = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_START, 0);
    const forebay_ir_event second = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_START, 1);
    const forebay_ir_event stop = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, 0);
    const forebay_ir_event second_stop = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, 1);
    forebay_ir_event text = start;
    text.block_kind = FOREBAY_IR_BLOCK_TEXT;
    const forebay_ir_event unsigned_one[] = {start, stop};
    const forebay_ir_event signed_one[] = {start, signature_at(0, "c2ln"), stop};
    const forebay_ir_event empty_one[] = {start, signature_at(0, ""), stop};
    const forebay_ir_event text_one[] = {text, stop};
    const forebay_ir_event beside[] = {start, second, signature_at(1, "c2ln"), second_stop, stop};
    const forebay_ir_event again[] = {start, signature_at(0, "c2ln"), stop, start, stop};
    for (int at_once = 0; at_once < 2; at_once++) {
        expect_frames(unsigned_one, 2, at_once, 1, SIGNATURE_FRAME("0", "forebay:") STOP_FRAME("0"), "unsigned");
        expect_frames(unsigned_one, 2, at_once, 0, STOP_FRAME("0"), "in a conversation that is not shared");
        expect_frames(signed_one, 3, at_once, 1, SIGNATURE_FRAME("0", "forebay:c2ln") STOP_FRAME("0"), "signed");
        expect_frames(empty_one, 3, at_once, 1, SIGNATURE_FRAME("0", "") SIGNATURE_FRAME("0", "forebay:") STOP_FRAME("0"), "signed with nothing");
        expect_frames(text_one, 2, at_once, 1, STOP_FRAME("0"), "a text");
        expect_frames(beside, 5, at_once, 1,
                      SIGNATURE_FRAME("1", "forebay:c2ln") STOP_FRAME("1") SIGNATURE_FRAME("0", "forebay:") STOP_FRAME("0"), "two open at once");
        expect_frames(again, 5, at_once, 1,
                      SIGNATURE_FRAME("0", "forebay:c2ln") STOP_FRAME("0") "event: content_block_start\ndata: {\"type\":\"content_block_start\","
                      "\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                      SIGNATURE_FRAME("0", "forebay:") STOP_FRAME("0"), "an index used again");
    }
}

/** The texts of every signature frame joined, as an application does that adds each to the last. */
static void join_signatures(const char *frames, char *joined, size_t room) {
    static const char START[] = "\"signature_delta\",\"signature\":\"";
    joined[0] = '\0';
    for (const char *at = strstr(frames, START); at != NULL; at = strstr(at, START)) {
        at += strlen(START);
        size_t length = strlen(joined);
        snprintf(joined + length, room - length, "%.*s", (int)strcspn(at, "\""), at);
    }
}

/** A signature in parts is one signature with one mark, however the parts fall on calls. */
static void a_signature_in_parts_comes_back_as_the_provider_sent_it(void) {
    const forebay_ir_event events[] = {event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_START, 0), signature_at(0, ""), signature_at(0, "ab"),
                                       signature_at(0, "cd"), signature_at(0, "ef"), event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, 0)};
    for (size_t step = 1; step <= 6; step += 5) {
        char frames[4096] = "";
        char joined[256];
        char body[1024];
        forebay_anthropic_stream_encoder *encoder = NULL;
        CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
        for (size_t index = 0; index < 6; index += step) {
            forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
            forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
            argument.encoder = encoder;
            argument.events = &events[index];
            argument.event_count = step;
            argument.shares_conversation = 1;
            CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
            strcat(frames, answer.bytes == NULL ? "" : (const char *)answer.bytes);
            anthropic()->release_body(NULL, &answer);
        }
        anthropic()->release_stream_encoder(NULL, encoder);
        join_signatures(frames, joined, sizeof joined);
        snprintf(body, sizeof body, BODY(USER "," ASSISTANT("{\"type\":\"thinking\",\"thinking\":\"other\",\"signature\":\"%s\"}," SAID) "," USER), joined);
        expect_cut(body, BODY(USER "," ASSISTANT(SAID) "," USER), "a signature in parts");
        forebay_anthropic_body_argument asked = SPISOR_INIT(forebay_anthropic_body_argument);
        forebay_anthropic_request_answer read = SPISOR_INIT(forebay_anthropic_request_answer);
        asked.bytes = (const uint8_t *)body;
        asked.length = strlen(body);
        asked.shares_conversation = 1;
        CHECK(anthropic()->decode_request(NULL, &asked, &read, NULL) == SPISOR_OK && read.request != NULL);
        const char *signature = read.request->messages[1].content[0].signature;
        if (signature == NULL || strcmp(signature, "abcdef") != 0) {
            support_failf("a signature in parts", "joined to %s, handed back as %s", joined, signature == NULL ? "(none)" : signature);
        }
        anthropic()->release_request(NULL, &read);
    }
}

/** Thinking of either kind may arrive whole, as a block this library does not know, and then has its mark at once. */
static void thinking_that_arrives_whole_is_marked_at_its_start(void) {
    static const struct {
        const char *type;
        const char *seal;
        const char *text;
        const char *expected;
    } WHOLE[] = {{"redacted_thinking", "data", "c2ln", "{\"type\":\"redacted_thinking\",\"data\":\"forebay:c2ln\"}"},
                 {"thinking", "signature", "c2ln", "{\"type\":\"thinking\",\"signature\":\"forebay:c2ln\"}"},
                 {"thinking", "signature", "", "{\"type\":\"thinking\",\"signature\":\"forebay:\"}"},
                 {"other", "data", "c2ln", "{\"type\":\"other\",\"data\":\"c2ln\"}"}};
    for (size_t index = 0; index < sizeof WHOLE / sizeof *WHOLE; index++) {
        spisor_entry members[2] = {{0}, {0}};
        spisor_value raw = {0};
        forebay_ir_block block = {0};
        members[0].key = "type";
        members[0].key_length = 4;
        members[0].value.kind = SPISOR_VALUE_TEXT;
        members[0].value.text = WHOLE[index].type;
        members[0].value.length = strlen(WHOLE[index].type);
        members[1].key = WHOLE[index].seal;
        members[1].key_length = strlen(WHOLE[index].seal);
        members[1].value.kind = SPISOR_VALUE_TEXT;
        members[1].value.text = WHOLE[index].text;
        members[1].value.length = strlen(WHOLE[index].text);
        raw.kind = SPISOR_VALUE_RECORD;
        raw.entries = members;
        raw.count = 2;
        block.kind = FOREBAY_IR_BLOCK_UNKNOWN;
        block.raw = &raw;
        forebay_ir_event events[] = {event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_START, 0), event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, 0)};
        events[0].block_kind = FOREBAY_IR_BLOCK_UNKNOWN;
        events[0].block = &block;
        forebay_anthropic_stream_encoder *encoder = NULL;
        forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
        forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
        CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
        argument.encoder = encoder;
        argument.events = events;
        argument.event_count = 2;
        argument.shares_conversation = 1;
        CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
        const char *frames = answer.bytes == NULL ? "" : (const char *)answer.bytes;
        if (strstr(frames, WHOLE[index].expected) == NULL || strstr(frames, "signature_delta") != NULL) {
            support_failf("thinking that arrives whole", "\n  expected %s\n  got      %s", WHOLE[index].expected, frames);
        }
        anthropic()->release_body(NULL, &answer);
        anthropic()->release_stream_encoder(NULL, encoder);
    }
}

/** Every allocation of a call fails in turn: nothing is written and nothing noted, so the same call then ends as it would have. */
static void a_mark_without_memory_is_written_by_the_next_call(void) {
    const forebay_ir_event start = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_START, 0);
    const forebay_ir_event stop = event_at(FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, 0);
    int64_t before = spisor_memory_live_blocks();
    for (uint64_t attempt = 1, has_failed = 1; has_failed && support_failures == 0; attempt++) {
        forebay_anthropic_stream_encoder *encoder = NULL;
        forebay_anthropic_stream_encode_argument argument = SPISOR_INIT(forebay_anthropic_stream_encode_argument);
        forebay_anthropic_body_answer answer = SPISOR_INIT(forebay_anthropic_body_answer);
        CHECK(anthropic()->stream_encoder_open(NULL, &encoder, NULL) == SPISOR_OK);
        argument.encoder = encoder;
        argument.events = &start;
        argument.event_count = 1;
        argument.shares_conversation = 1;
        CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
        anthropic()->release_body(NULL, &answer);
        argument.events = &stop;
        spisor_memory_fail_at(attempt);
        spisor_status status = anthropic()->stream_encode(NULL, &argument, &answer, NULL);
        has_failed = (uint64_t)spisor_memory_failed();
        spisor_memory_fail_at(0);
        CHECK(status == (has_failed ? SPISOR_OUT_OF_MEMORY : SPISOR_OK));
        if (has_failed) {
            CHECK(anthropic()->stream_encode(NULL, &argument, &answer, NULL) == SPISOR_OK);
        }
        CHECK(answer.bytes != NULL && strcmp((const char *)answer.bytes, SIGNATURE_FRAME("0", "forebay:") STOP_FRAME("0")) == 0);
        anthropic()->release_body(NULL, &answer);
        anthropic()->release_stream_encoder(NULL, encoder);
        CHECK(spisor_memory_live_blocks() == before);
    }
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
    a_providers_unsigned_thinking_goes_out_marked();
    a_streams_unsigned_thinking_is_marked_as_it_ends();
    a_signature_in_parts_comes_back_as_the_provider_sent_it();
    thinking_that_arrives_whole_is_marked_at_its_start();
    a_mark_without_memory_is_written_by_the_next_call();
    a_prompt_names_its_models();
    a_cut_without_memory_says_so();
    return support_summary("anthropic_shared_test");
}

#include "support.h"

#include "forebay/anthropic.h"
#include "forebay/routing.h"
#include "kept_servers.h"
#include "routing_blocks.h"
#include "spisor/definition.h"

/**
 * @file
 * Every line a step has its user told is taken out of the conversation again, whatever its provider, model and account are called: a
 * step raises it over such names, and the text goes as a block before an answer through both ways a request takes on.
 */

#define CHECK(condition)                                                 \
    do {                                                                 \
        if (!(condition)) {                                              \
            support_failf("line", "%d: %s", __LINE__, #condition);       \
        }                                                                \
    } while (0)

#define ANSWER "{\"type\":\"text\",\"text\":\"hi\"}"
#define NATIVE "acme-large"

/** Names with the end of a sentence, a line break, a tab, what JSON escapes, and what each line ends with. */
static const char *const NAMES[] = {
    "alpha",
    "Acme Inc. Cloud",
    "Big. Model",
    "Big.",
    "in\ntwo",
    "in\r\n\n\ttwo\x7f",
    "C\\new \"model\"\\",
    "C\\\\n",
    "a. b",
    "x was refused, so another one answers until you change it. y",
    "x Put the model in a slot of the model map to keep it at one. y",
    "x One provider has not said which models it serves. y",
    "x answers. y",
    "x. Open a new one to use it; until then y answers.",
};
#define NAME_COUNT (sizeof NAMES / sizeof *NAMES)

typedef struct scenario {
    forebay_slot slots[2];
    size_t slot_count;
    const char *model;
    const char *served_before;
    const forebay_own_service *own;
    const forebay_report *report;
    uint32_t takes_model_id;
    uint32_t notice;
} scenario;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static const forebay_anthropic_definition *anthropic(void) {
    return (const forebay_anthropic_definition *)forebay_anthropic_definition_of();
}

static cJSON *text_block(const char *text) {
    cJSON *block = cJSON_CreateObject();
    cJSON_AddStringToObject(block, "type", "text");
    cJSON_AddStringToObject(block, "text", text);
    return block;
}

/** The body of a conversation whose one answer has the line before it, to free. */
static char *body_after(const char *line) {
    cJSON *body = cJSON_Parse("{\"model\":\"m\",\"messages\":[{\"role\":\"user\",\"content\":\"hello\"},{\"role\":\"assistant\",\"content\":[]},"
                              "{\"role\":\"user\",\"content\":\"more\"}]}");
    cJSON *content = cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(body, "messages"), 1), "content");
    char text[2048];
    snprintf(text, sizeof text, "%s\n\n", line);
    cJSON_AddItemToArray(content, text_block(text));
    cJSON_AddItemToArray(content, cJSON_Parse(ANSWER));
    char *printed = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    return printed;
}

static void expect_taken_off(const char *line, const char *label) {
    forebay_anthropic_body_argument argument = SPISOR_INIT(forebay_anthropic_body_argument);
    forebay_anthropic_own_body_answer cut = SPISOR_INIT(forebay_anthropic_own_body_answer);
    forebay_anthropic_request_answer read = SPISOR_INIT(forebay_anthropic_request_answer);
    char *body = body_after(line);
    argument.bytes = (const uint8_t *)body;
    argument.length = strlen(body);
    if (anthropic()->own_service_body(NULL, &argument, &cut, NULL) != SPISOR_OK || !cut.is_cut ||
        strstr((const char *)cut.bytes, "forebay: ") != NULL || strstr((const char *)cut.bytes, ANSWER) == NULL) {
        support_failf(label, "not cut from the body for the own service: %s", line);
    }
    if (anthropic()->decode_request(NULL, &argument, &read, NULL) != SPISOR_OK || read.request == NULL ||
        read.request->messages[1].content_count != 1) {
        support_failf(label, "read as a part of the conversation: %s", line);
    }
    anthropic()->release_own_service_body(NULL, &cut);
    anthropic()->release_request(NULL, &read);
    cJSON_free(body);
}

static int is_on_one_line(const char *text) {
    for (; *text != '\0'; text++) {
        if ((unsigned char)*text < ' ' || *text == '\x7f') {
            return 0;
        }
    }
    return 1;
}

static void expect_notice(const forebay_step_answer *answer, uint32_t kind, const char *label) {
    for (size_t index = 0; index < answer->notice_count; index++) {
        if (answer->notices[index].kind == kind) {
            if (!is_on_one_line(answer->notices[index].text)) {
                support_failf(label, "not on one line: %s", answer->notices[index].text);
            }
            expect_taken_off(answer->notices[index].text, label);
            return;
        }
    }
    support_failf(label, "notice %u was not raised, the step's kind is %u: %s", (unsigned)kind, (unsigned)answer->kind,
                  answer->message == NULL ? "" : answer->message);
}

/** A file saying that `provider` served the model last, to free. */
static char *served_by(const char *provider, const char *model) {
    char *folder = support_scratch();
    char *file = support_join(folder, "served.json");
    cJSON *document = cJSON_Parse("{\"format\":1,\"served\":{}}");
    cJSON *entry = cJSON_AddObjectToObject(cJSON_GetObjectItem(document, "served"), model);
    cJSON_AddStringToObject(entry, "provider", provider);
    cJSON_AddNumberToObject(entry, "at", 0);
    char *text = cJSON_PrintUnformatted(document);
    support_write(file, text);
    cJSON_free(text);
    cJSON_Delete(document);
    free(folder);
    return file;
}

/** Asks for the scenario's model, which `provider` offers under `model`, and expects its line, on the first step or after its report. */
static void expect_told(const scenario *asked, const char *provider, const char *model, const char *label) {
    const char *providers[] = {provider, "spare"};
    forebay_catalog_model offered = {model, "", 0, 0, 0, 0, 0, NULL, 0};
    forebay_catalog_model spare = {"spare-large", "", 0, 0, 0, 0, 0, NULL, 0};
    forebay_catalog_provider catalog[] = {{provider, &offered, 1, 0, NULL, 0, NULL}, {"spare", &spare, 1, 0, NULL, 0, NULL}};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_session_plan plan = SPISOR_INIT(forebay_session_plan);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    forebay_step_answer later = SPISOR_INIT(forebay_step_answer);
    char *file = asked->served_before == NULL ? NULL : served_by(asked->served_before, asked->model);
    profile.native_model_pattern = "^acme-";
    argument.providers = providers;
    argument.provider_count = 2;
    argument.profile = &profile;
    argument.slots = asked->slots;
    argument.slot_count = asked->slot_count;
    argument.catalog = catalog;
    argument.catalog_count = 2;
    argument.model = asked->model;
    argument.interface_command = "host-cli ui";
    argument.takes_model_id = asked->takes_model_id;
    argument.servers = servers_from(file);
    argument.session = &plan;
    argument.own_service = asked->own;
    argument.refreshed = 1;
    if (routing()->step(NULL, &argument, &answer, NULL) != SPISOR_OK) {
        support_fail(label, "the step was refused");
    } else if (asked->report == NULL) {
        expect_notice(&answer, asked->notice, label);
    } else {
        argument.walk = answer.walk;
        argument.report = asked->report;
        argument.refreshed = 0;
        CHECK(routing()->step(NULL, &argument, &later, NULL) == SPISOR_OK);
        expect_notice(&later, asked->notice, label);
    }
    routing()->release_walk(NULL, answer.walk);
    routing()->release_walk(NULL, later.walk);
    routing()->release_step_answer(NULL, &answer);
    routing()->release_step_answer(NULL, &later);
    routing()->release_servers(NULL, argument.servers);
    free(file);
}

static void tell_of_a_change(const char *provider, const char *model) {
    scenario changed = {.model = model, .served_before = "gone. by", .notice = FOREBAY_NOTICE_PROVIDER_CHANGED};
    expect_told(&changed, provider, model, "a change");
    changed.served_before = provider;
    expect_told(&changed, "beta", model, "a change from it");
}

static void tell_of_a_doubt(const char *provider, const char *model) {
    scenario unsure = {.slots = {{"$routing.unanswered", NULL, 0}}, .slot_count = 1, .model = model, .notice = FOREBAY_NOTICE_PROVIDER_UNSURE};
    expect_told(&unsure, provider, model, "a doubt");
    unsure.takes_model_id = 1;
    expect_told(&unsure, provider, model, "a doubt, with a way out");
}

static void tell_of_a_refused_key(const char *provider, const char *model) {
    const forebay_assignment chain[] = {{provider, model, "", 0}, {"spare", "spare-large", "", 0}};
    forebay_report refused = SPISOR_INIT(forebay_report);
    refused.kind = FOREBAY_REPORT_FAILURE;
    refused.status = 401;
    scenario key = {.slots = {{"default", chain, 2}}, .slot_count = 1, .model = NATIVE, .report = &refused, .notice = FOREBAY_NOTICE_KEY_REFUSED};
    expect_told(&key, provider, model, "a refused key");
}

static void tell_of_a_login(const char *provider, const char *model) {
    const forebay_assignment chain[] = {{NULL, NULL, NULL, 0}, {provider, model, "", 0}};
    forebay_own_service own = SPISOR_INIT(forebay_own_service);
    own.placeholder_authorization = "Bearer placeholder";
    own.sign_in = "type /login";
    own.login = "Acme login";
    own.now = 1000000;
    scenario missing = {.slots = {{"default", chain, 2}}, .slot_count = 1, .model = NATIVE, .own = &own, .notice = FOREBAY_NOTICE_LOGIN_MISSING};
    expect_told(&missing, provider, model, "a missing login");
    const forebay_pair login = {"authorization", "Bearer own"};
    forebay_report refused = SPISOR_INIT(forebay_report);
    refused.kind = FOREBAY_REPORT_FAILURE;
    refused.status = 401;
    own.headers = &login;
    own.header_count = 1;
    own.refused_at = 999000;
    own.is_refused_login = 1;
    missing.report = &refused;
    missing.notice = FOREBAY_NOTICE_LOGIN_REFUSED;
    expect_told(&missing, provider, model, "a refused login");
}

/** The words of a refusal are one line too, so no name can write another into the application's screen. */
static void a_refusal_stands_on_one_line(void) {
    static const char *const RUNNING[] = {"in\ntwo", "beta"};
    static const forebay_catalog_model LARGE = {"my\tlarge", "", 0, 0, 0, 0, 0, NULL, 0};
    static const forebay_catalog_provider BOTH[] = {{"in\ntwo", &LARGE, 1, 0, NULL, 0, NULL}, {"beta", &LARGE, 1, 0, NULL, 0, NULL}};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    profile.native_model_pattern = "^acme-";
    argument.providers = RUNNING;
    argument.provider_count = 2;
    argument.profile = &profile;
    argument.catalog = BOTH;
    argument.catalog_count = 2;
    argument.model = "my\tlarge";
    argument.interface_command = "host-cli ui";
    CHECK(routing()->step(NULL, &argument, &answer, NULL) == SPISOR_OK);
    CHECK(answer.message != NULL && strcmp(answer.message, "my large is offered by more than one provider: pick in two:my large or beta:my large in "
                                                           "the application's own list, then send the prompt again") == 0);
    routing()->release_step_answer(NULL, &answer);
}

int main(void) {
    for (size_t index = 0; index < NAME_COUNT; index++) {
        const char *provider = NAMES[index];
        const char *model = NAMES[(index * 5 + 3) % NAME_COUNT];
        tell_of_a_change(provider, model);
        tell_of_a_doubt(provider, model);
        tell_of_a_refused_key(provider, model);
        tell_of_a_login(provider, model);
    }
    a_refusal_stands_on_one_line();
    return support_summary("told_line_test");
}

#include "support.h"

#include "forebay/routing.h"
#include "spisor/definition.h"

/**
 * @file
 * A model the user set to the application's own login: who answers a request for it, what becomes of an answer of the
 * application's own service, and that nothing the user did not set reaches it. Each case is one step, written as the words
 * step_text gives it.
 */

#define OWN_MODEL "acme-large-1"
#define NOW 1000000.0
#define LATER 5000000.0

static const forebay_assignment OWN = {NULL, NULL, NULL, 0};
static const forebay_assignment BETA = {"beta", "beta-large", "Beta Large", 0};
static const forebay_assignment OWN_FIRST[2] = {{NULL, NULL, NULL, 0}, {"beta", "beta-large", "Beta Large", 0}};
static const forebay_assignment OWN_LAST[2] = {{"beta", "beta-large", "Beta Large", 0}, {NULL, NULL, NULL, 0}};
static const forebay_assignment OWN_BETWEEN[3] = {
    {"alpha", "alpha-large", "Alpha Large", 0}, {NULL, NULL, NULL, 0}, {"beta", "beta-large", "Beta Large", 0}};

static const forebay_pair LOGIN = {"Authorization", "Bearer the-users-own"};
static const forebay_pair PLACEHOLDER = {"authorization", "Bearer placeholder"};
static const char *const KEY_HEADERS[1] = {"x-api-key"};
static const char *const RUNNING[1] = {"beta"};

typedef struct scenario {
    const forebay_assignment *chain;
    size_t chain_count;
    const char *model;
    uint32_t operation;
    const forebay_pair *login;
    int is_beta_running;
    double rest_until;
    const char *const *models;
    size_t model_count;
    uint32_t has_body;
    double refused_at;
    uint32_t is_refused_login;
    /** The two providers that run, NULL for beta alone. */
    const char *const *running;
} scenario;

static scenario asking(const forebay_assignment *chain, size_t count) {
    return (scenario){chain, count, OWN_MODEL, FOREBAY_OPERATION_MESSAGE, &LOGIN, 1, 0, NULL, 0, 1, 0, 0, NULL};
}

/** One step's answer as words, its reply's or log's text after a bar. */
typedef struct told {
    char step[1024];
    char log[1024];
    char notice[512];
    double rest_until;
    uint32_t is_login_refused;
    uint32_t closes_connection;
    int is_final;
    forebay_walk *walk;
} told;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static void write_step(const forebay_step_answer *answer, char *text, size_t room) {
    static const char *const kinds[] = {"none", "pass", "refresh", "provider", "reply", "end", "done", "estimate", "here", "session", "own", "own's answer"};
    const char *kind = answer->kind <= 11 ? kinds[answer->kind] : "unknown";
    if (answer->kind == FOREBAY_STEP_CALL_PROVIDER) {
        snprintf(text, room, "%s %s %s", kind, answer->provider, answer->model);
    } else if (answer->kind == FOREBAY_STEP_REPLY) {
        snprintf(text, room, "%s %u of %u|%s", kind, answer->status, answer->reply_kind, answer->message == NULL ? "" : answer->message);
    } else {
        snprintf(text, room, "%s", kind);
    }
}

/** Whether the client is told, once and for all, not to repeat the request. */
static int forbids_repeating(const forebay_step_answer *answer) {
    int said = 0;
    int is_repeated = 0;
    for (size_t index = 0; index < answer->header_count; index++) {
        int is_it = strcmp(answer->headers[index].name, "x-should-retry") == 0 || strcmp(answer->headers[index].name, "X-Should-Retry") == 0;
        said += is_it;
        is_repeated += is_it && strcmp(answer->headers[index].value, "false") != 0;
    }
    return said == 1 && is_repeated == 0;
}

static told step_with(const forebay_step_argument *argument) {
    told result = {"", "", "", 0, 0, 0, 0, NULL};
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (routing()->step(NULL, argument, &answer, &refusal) != SPISOR_OK) {
        snprintf(result.step, sizeof result.step, "refused|%s", refusal.detail == NULL ? "" : refusal.detail);
    } else {
        write_step(&answer, result.step, sizeof result.step);
        snprintf(result.log, sizeof result.log, "%s", answer.log_count == 0 ? "" : answer.log[answer.log_count - 1].message);
        snprintf(result.notice, sizeof result.notice, "%s", answer.notice_count == 0 ? "" : answer.notices[0].text);
        result.rest_until = answer.has_rest_until ? answer.rest_until : 0;
        result.is_login_refused = answer.is_login_refused;
        result.closes_connection = answer.closes_connection;
        result.is_final = forbids_repeating(&answer);
        result.walk = answer.walk;
    }
    routing()->release_step_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
    return result;
}

static forebay_own_service own_service_of(const scenario *asked) {
    forebay_own_service own = SPISOR_INIT(forebay_own_service);
    own.headers = asked->login;
    own.header_count = asked->login == NULL ? 0 : 1;
    own.placeholder_authorization = "Bearer placeholder";
    own.placeholder_key_headers = KEY_HEADERS;
    own.placeholder_key_header_count = 1;
    own.now = NOW;
    own.has_rest_until = asked->rest_until > 0;
    own.rest_until = asked->rest_until;
    own.models = asked->models;
    own.model_count = asked->model_count;
    own.has_body = asked->has_body;
    own.refused_at = asked->refused_at;
    own.is_refused_login = asked->is_refused_login;
    own.sign_in = "type /login";
    own.login = "Claude login";
    return own;
}

static const forebay_session_plan NO_PLAN = {(uint32_t)sizeof(forebay_session_plan), NULL, 0, NULL, NULL};

/** What a step is asked beside the scenario: the slots a catalog answered, the session's plan and the models offered. */
typedef struct surroundings {
    const forebay_slot *slots;
    size_t slot_count;
    const forebay_session_plan *plan;
    const forebay_catalog_provider *catalog;
} surroundings;

static const forebay_catalog_model ALPHA_LARGE = {"alpha-large", "Alpha Large", 0, 0, 0, 0, 0, NULL, 0};
static const forebay_catalog_model BETA_LARGE = {"beta-large", "Beta Large", 0, 0, 0, 0, 0, NULL, 0};
/** What the providers offer where a scenario says nothing of it. */
static const forebay_catalog_provider BOTH_OFFER[2] = {{"alpha", &ALPHA_LARGE, 1, 0, NULL, 0, NULL}, {"beta", &BETA_LARGE, 1, 0, NULL, 0, NULL}};

static told step_among(const scenario *asked, const surroundings *around, int knows_own_service, const forebay_walk *walk,
                       const forebay_report *report) {
    forebay_own_service own = own_service_of(asked);
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    profile.native_model_pattern = "^acme-";
    argument.providers = RUNNING;
    argument.provider_count = asked->is_beta_running ? 1 : 0;
    if (asked->running != NULL) {
        argument.providers = asked->running;
        argument.provider_count = 2;
    }
    argument.profile = &profile;
    argument.slots = around->slots;
    argument.slot_count = around->slot_count;
    argument.catalog = around->catalog == NULL ? BOTH_OFFER : around->catalog;
    argument.catalog_count = around->catalog == NULL ? 2 : 1;
    argument.model = asked->model;
    argument.operation = asked->operation;
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/settings.json";
    argument.session = around->plan;
    argument.own_service = knows_own_service ? &own : NULL;
    argument.walk = walk;
    argument.report = report;
    return step_with(&argument);
}

static told step_of(const scenario *asked, int knows_own_service, const forebay_walk *walk, const forebay_report *report) {
    forebay_slot slot = {"large", asked->chain, asked->chain_count};
    surroundings around = {&slot, 1, &NO_PLAN, NULL};
    return step_among(asked, &around, knows_own_service, walk, report);
}

static void expect_text(const char *actual, const char *expected, const char *label) {
    if (strcmp(actual, expected) != 0) {
        support_failf(label, "expected \"%s\"\n  got      \"%s\"", expected, actual);
    }
}

static void expect_first(scenario asked, const char *expected, const char *label) {
    told answer = step_of(&asked, 1, NULL, NULL);
    expect_text(answer.step, expected, label);
    routing()->release_walk(NULL, answer.walk);
}

static void the_chain_is_followed_in_the_users_order(void) {
    expect_first(asking(&OWN, 1), "own", "the login alone");
    expect_first(asking(OWN_FIRST, 2), "own", "the login first");
    expect_first(asking(OWN_LAST, 2), "provider beta beta-large", "the login last");
    scenario away = asking(OWN_LAST, 2);
    away.is_beta_running = 0;
    expect_first(away, "own", "the login after a provider that does not run");
    expect_first(asking(OWN_BETWEEN, 3), "own", "the login between two, the first not running");
}

static void what_the_user_did_not_set_never_reaches_it(void) {
    expect_first(asking(&BETA, 1), "provider beta beta-large", "a slot without it");
    scenario away = asking(&BETA, 1);
    away.is_beta_running = 0;
    expect_first(away,
                 "reply 503 of 2|the provider beta is not running, so nothing serves " OWN_MODEL ": map the model to another provider "
                 "in routing.modelMap of /settings.json, then send the prompt again, or enable it, then close every window and start again",
                 "a slot without it whose provider is gone");
    scenario batch = asking(&BETA, 1);
    batch.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    expect_first(batch,
                 "reply 400 of 5|this session's models are served by its providers, which take no batch and no other request of "
                 "this kind, and its prompt is not sent to the upstream: send it to /v1/messages",
                 "a batch where no slot has it");
}

static void a_login_is_needed_and_told_from_the_placeholder(void) {
    static const forebay_pair KEY = {"X-Api-Key", "the-users-key"};
    static const forebay_pair PLACEHOLDER_KEY = {"x-api-key", "placeholder"};
    static const forebay_pair BLANK = {"authorization", " "};
    static const forebay_pair OTHER = {"x-app", "cli"};
    const char *missing =
        "reply 503 of 2|" OWN_MODEL " goes to your own login, but this window was opened without it: open a new "
        "window, or map the model to another target in routing.modelMap of /settings.json, then "
        "send the prompt again";
    const forebay_pair *const none[] = {NULL, &PLACEHOLDER, &PLACEHOLDER_KEY, &BLANK, &OTHER};
    scenario asked = asking(&OWN, 1);
    asked.login = &KEY;
    expect_first(asked, "own", "a key of the user's own");
    for (size_t index = 0; index < sizeof none / sizeof none[0]; index++) {
        asked.login = none[index];
        expect_first(asked, missing, "no login");
    }
    scenario both = asking(OWN_FIRST, 2);
    both.login = NULL;
    told answer = step_of(&both, 1, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "no login, another target");
    expect_text(answer.log, "your own login was passed over for " OWN_MODEL ": this window was opened without it", "and why");
    routing()->release_walk(NULL, answer.walk);
}

/** The most a provider beside the login, or alone, is asked to write, 0 for as much as the application named. */
static double most_output_of(const forebay_assignment *chain, size_t count, forebay_catalog_model model) {
    scenario asked = asking(chain, count);
    forebay_own_service own = own_service_of(&asked);
    forebay_slot slot = {"large", chain, count};
    forebay_catalog_provider offered = {"beta", &model, 1, 0, NULL, 0, NULL};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    profile.default_output = 64000;
    profile.native_model_pattern = "^acme-";
    own.header_count = 0;
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/settings.json";
    argument.providers = RUNNING;
    argument.provider_count = 1;
    argument.profile = &profile;
    argument.slots = &slot;
    argument.slot_count = 1;
    argument.catalog = &offered;
    argument.catalog_count = 1;
    argument.model = OWN_MODEL;
    argument.operation = FOREBAY_OPERATION_MESSAGE;
    argument.own_service = &own;
    int is_called = routing()->step(NULL, &argument, &answer, NULL) == SPISOR_OK && answer.kind == FOREBAY_STEP_CALL_PROVIDER;
    double most = !is_called ? -1 : answer.has_most_output ? (double)answer.most_output : 0;
    routing()->release_walk(NULL, answer.walk);
    routing()->release_step_answer(NULL, &answer);
    return most;
}

static void a_reply_measured_for_the_applications_own_model_is_lowered(void) {
    const forebay_catalog_model small = {"beta-large", NULL, 1, 65536, 0, 0, 0, NULL, 0};
    const forebay_catalog_model brief = {"beta-large", NULL, 1, 131072, 1, 8192, 0, NULL, 0};
    const forebay_catalog_model untold = {"beta-large", NULL, 0, 0, 0, 0, 0, NULL, 0};
    if (most_output_of(OWN_FIRST, 2, small) != 16384 || most_output_of(OWN_LAST, 2, brief) != 8192 ||
        most_output_of(OWN_FIRST, 2, untold) != 64000) {
        support_fail("beside the login", "another most than the model's limit or a quarter of its context");
    }
    if (most_output_of(&BETA, 1, brief) != 0) {
        support_fail("without the login", "a maximum the application named for the model was lowered");
    }
}

/**
 * What a request for `model` goes to with these slots, `beta` offering `offered`.
 */
static void expect_routed(const forebay_slot *slots, size_t count, const char *offered, const char *model, const char *expected) {
    scenario asked = asking(NULL, 0);
    forebay_own_service own = own_service_of(&asked);
    forebay_catalog_model held = {.id = offered};
    forebay_catalog_provider catalog = {"beta", &held, 1, 0, NULL, 0, NULL};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_session_plan plan = SPISOR_INIT(forebay_session_plan);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    profile.native_model_pattern = "^acme-";
    argument.providers = RUNNING;
    argument.provider_count = 1;
    argument.profile = &profile;
    argument.slots = slots;
    argument.slot_count = count;
    argument.catalog = &catalog;
    argument.catalog_count = 1;
    argument.model = model;
    argument.refreshed = 1;
    argument.operation = FOREBAY_OPERATION_MESSAGE;
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/settings.json";
    argument.session = &plan;
    argument.own_service = &own;
    told answer = step_with(&argument);
    expect_text(answer.step, expected, model);
    routing()->release_walk(NULL, answer.walk);
}

/** A provider may offer a model under the very name the application asks its own service for. */
static void a_providers_model_behind_the_login_leads_no_other_name_to_it(void) {
    static const forebay_assignment behind[2] = {{NULL, NULL, NULL, 0}, {"beta", "acme-small-1", "Small", 0}};
    static const forebay_assignment alone[1] = {{"beta", "acme-small-1", "Small", 0}};
    static const forebay_slot both[2] = {{"large", behind, 2}, {"small", alone, 1}};
    expect_routed(both, 2, "acme-small-1", "acme-small-1", "provider beta acme-small-1");
    static const forebay_slot stands_in[2] = {{"large", behind, 2}, {"default", behind, 2}};
    expect_routed(stands_in, 2, "acme-small-1", "acme-small-1", "own");
    expect_routed(both, 2, "acme-small-1", "acme-large-1", "own");
}

static void only_a_model_of_the_applications_own_is_sent_there(void) {
    static const forebay_assignment chain[2] = {{"beta", "beta-large", "Beta Large", 0}, {NULL, NULL, NULL, 0}};
    scenario asked = asking(chain, 2);
    asked.model = "beta-large";
    asked.is_beta_running = 0;
    expect_first(asked,
                 "reply 503 of 2|the provider beta is not running, so nothing serves beta-large: pick another model in the "
                 "application's own list, then send the prompt again, or enable it, then close every window and start again",
                 "a provider's model, though the login follows");
    asked = asking(&OWN, 1);
    asked.model = "other-large";
    expect_first(asked, "refresh", "a picked model of nobody");
}

static void a_host_that_cannot_send_there_passes_it_over(void) {
    scenario both = asking(OWN_FIRST, 2);
    told answer = step_of(&both, 0, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "another target");
    expect_text(answer.log, "your own login was passed over for " OWN_MODEL ": this application cannot use that login",
                "and why");
    routing()->release_walk(NULL, answer.walk);
}

static told after(scenario asked, uint32_t kind, uint32_t status, double wait) {
    static const forebay_pair HEADERS[1] = {{"x-from", "upstream"}};
    forebay_report report = SPISOR_INIT(forebay_report);
    report.kind = kind;
    report.status = status;
    report.headers = HEADERS;
    report.header_count = 1;
    report.message = kind == FOREBAY_REPORT_THROWN ? "it could not be reached" : NULL;
    report.has_retry_after = wait > 0;
    report.retry_after_milliseconds = wait;
    report.now = NOW;
    told first = step_of(&asked, 1, NULL, NULL);
    expect_text(first.step, "own", "the login is asked");
    told next = step_of(&asked, 1, first.walk, &report);
    routing()->release_walk(NULL, first.walk);
    return next;
}

static void expect_after(scenario asked, uint32_t status, double wait, const char *expected, double rest_until, const char *label) {
    told next = after(asked, FOREBAY_REPORT_FAILURE, status, wait);
    expect_text(next.step, expected, label);
    if (next.rest_until != rest_until) {
        support_failf(label, "rests until %.0f, not %.0f", next.rest_until, rest_until);
    }
    routing()->release_walk(NULL, next.walk);
}

static void what_falls_over_and_what_is_the_clients(void) {
    static const uint32_t OVER[] = {402, 403, 429, 502, 503, 504, 529};
    static const uint32_t HANDED[] = {400, 404, 413, 422, 500};
    for (size_t index = 0; index < sizeof OVER / sizeof OVER[0]; index++) {
        expect_after(asking(OWN_FIRST, 2), OVER[index], 0, "provider beta beta-large", 0, "falls over");
        expect_after(asking(&OWN, 1), OVER[index], 0, "own's answer", 0, "with nobody after it, its own answer");
        scenario away = asking(OWN_FIRST, 2);
        away.is_beta_running = 0;
        expect_after(away, OVER[index], 0, "own's answer", 0, "with nobody running after it, its own answer");
    }
    for (size_t index = 0; index < sizeof HANDED / sizeof HANDED[0]; index++) {
        expect_after(asking(OWN_FIRST, 2), HANDED[index], 0, "own's answer", 0, "a fault of the request");
    }
    told thrown = after(asking(OWN_FIRST, 2), FOREBAY_REPORT_THROWN, 0, 0);
    expect_text(thrown.step, "provider beta beta-large", "a service that cannot be reached");
    routing()->release_walk(NULL, thrown.walk);
}

/** Expects what becomes of a refused login, and whether the user is told, given what the host knows of refusals before. */
static void expect_refused(double refused_at, uint32_t is_refused_login, const char *expected, int is_told, const char *label) {
    scenario asked = asking(OWN_FIRST, 2);
    asked.refused_at = refused_at;
    asked.is_refused_login = is_refused_login;
    told answer = after(asked, FOREBAY_REPORT_FAILURE, 401, 0);
    expect_text(answer.step, expected, label);
    expect_text(answer.notice, is_told ? "forebay: Your own login was refused, so another model answers until you sign in again: type /login." : "", label);
    if (!answer.is_login_refused) {
        support_fail(label, "the host is not told that the login was refused");
    }
    routing()->release_walk(NULL, answer.walk);
}

static void a_refused_login_is_its_clients_to_renew_first(void) {
    const double long_ago = NOW - 100000;
    expect_refused(0, 0, "own's answer", 0, "the first refusal");
    expect_refused(NOW - 2000, 1, "provider beta beta-large", 1, "the same login again");
    expect_refused(long_ago, 1, "provider beta beta-large", 1, "the same login much later");
    expect_refused(NOW - 2000, 0, "provider beta beta-large", 1, "a renewed one that is refused too");
    expect_refused(long_ago, 0, "own's answer", 0, "another login, much later");
}

static void a_call_that_stands_in_for_a_provider_that_is_away_lets_it_join(void) {
    scenario away = asking(OWN_LAST, 2);
    away.is_beta_running = 0;
    told in_place = step_of(&away, 1, NULL, NULL);
    scenario there = asking(OWN_FIRST, 2);
    told first = step_of(&there, 1, NULL, NULL);
    if (!in_place.closes_connection || first.closes_connection) {
        support_fail("the connection", "is to end with an answer in place of a provider that does not run, and no other");
    }
    routing()->release_walk(NULL, in_place.walk);
    routing()->release_walk(NULL, first.walk);
}

static void a_limit_is_remembered_and_waited_out(void) {
    expect_after(asking(OWN_FIRST, 2), 429, LATER - NOW, "provider beta beta-large", LATER, "until its reset");
    expect_after(asking(&OWN, 1), 429, LATER - NOW, "own's answer", LATER, "with nobody after it too");
    expect_after(asking(OWN_FIRST, 2), 529, 9000, "provider beta beta-large", 0, "an overload is no limit");
    scenario resting = asking(OWN_FIRST, 2);
    resting.rest_until = LATER;
    told answer = step_of(&resting, 1, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "while it rests");
    expect_text(answer.log, "your own login is still limited, so the next chain entry serves " OWN_MODEL, "and why");
    forebay_report failed = SPISOR_INIT(forebay_report);
    failed.kind = FOREBAY_REPORT_THROWN;
    failed.message = "gone";
    told refused = step_of(&resting, 1, answer.walk, &failed);
    expect_text(refused.step, "reply 0 of 4|", "a limit is what is told when the other fails too");
    routing()->release_walk(NULL, refused.walk);
    routing()->release_walk(NULL, answer.walk);
    resting.is_beta_running = 0;
    expect_first(resting, "own", "with nobody else it is asked all the same");
    resting.is_beta_running = 1;
    resting.rest_until = NOW;
    expect_first(resting, "own", "once it is over");
}

static void the_user_is_told_who_answered(void) {
    told next = after(asking(OWN_FIRST, 2), FOREBAY_REPORT_FAILURE, 429, 1000);
    forebay_report served = SPISOR_INIT(forebay_report);
    served.kind = FOREBAY_REPORT_STREAMED;
    scenario asked = asking(OWN_FIRST, 2);
    told done = step_of(&asked, 1, next.walk, &served);
    expect_text(done.step, "done", "served by the other");
    expect_text(done.notice, "your own login could not serve the request, so beta's beta-large answered in its place.", "the notice");
    routing()->release_walk(NULL, done.walk);
    routing()->release_walk(NULL, next.walk);
}

static void tokens_are_counted_by_whoever_would_answer(void) {
    scenario count = asking(OWN_FIRST, 2);
    count.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect_first(count, "own", "by the login's service");
    expect_after(count, 429, 1000, "estimate", 0, "estimated once counting is limited, which limits no message");
    expect_after(count, 401, 0, "estimate", 0, "estimated for a refused login, which its next message tells of");
    count.rest_until = LATER;
    expect_first(count, "estimate", "estimated while it rests");
    scenario alone = asking(&OWN, 1);
    alone.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect_after(alone, 529, 0, "estimate", 0, "estimated with nobody after it");
    expect_after(alone, 500, 0, "estimate", 0, "estimated when the service fails");
    expect_after(alone, 400, 0, "own's answer", 0, "a fault of the request is told");
    scenario last = asking(OWN_LAST, 2);
    last.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect_first(last, "estimate", "estimated for a provider");
}

static void a_batch_goes_there_when_every_model_in_it_does(void) {
    static const char *const SET[2] = {OWN_MODEL, "acme-large-2"};
    static const char *const MIXED[2] = {OWN_MODEL, "acme-small-1"};
    scenario batch = asking(OWN_LAST, 2);
    batch.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    batch.model = NULL;
    batch.models = SET;
    batch.model_count = 2;
    expect_first(batch, "pass", "whatever comes before it");
    batch.models = MIXED;
    expect_first(batch,
                 "reply 400 of 5|a batch, and any other request but /v1/messages, goes to your own login alone, and acme-small-1 is "
                 "not mapped to it: leave it out or send it to /v1/messages",
                 "one model in it is not set to it");
    batch.models = SET;
    batch.login = &PLACEHOLDER;
    expect_first(batch,
                 "reply 400 of 5|this session's models are served by its providers, which take no batch and no other request of "
                 "this kind, and its prompt is not sent to the upstream: send it to /v1/messages",
                 "no login");
    batch.login = &LOGIN;
    batch.model_count = 0;
    expect_first(batch,
                 "reply 400 of 5|this session's models are served by its providers, which take no batch and no other request of "
                 "this kind, and its prompt is not sent to the upstream: send it to /v1/messages",
                 "a body that names no model");
    batch.has_body = 0;
    expect_first(batch, "pass", "no body, as to read or cancel one");
}

static void a_lookup_goes_where_its_model_goes_first(void) {
    scenario lookup = asking(OWN_FIRST, 2);
    lookup.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    lookup.has_body = 0;
    expect_first(lookup, "pass", "to the login's service");
    lookup.login = NULL;
    expect_first(lookup, "here", "without a login");
    scenario last = asking(OWN_LAST, 2);
    last.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    expect_first(last, "here", "where a provider comes first");
    lookup.login = &LOGIN;
    lookup.model = NULL;
    expect_first(lookup, "here", "a listing");
    lookup.model = OWN_MODEL;
    lookup.has_body = 1;
    expect_first(lookup, "here", "a prompt that cannot be read, though the login answers its model");
}

/** One step over another chain than the walk began with, as after the user changed the map meanwhile. */
static void expect_followed(scenario began, scenario now, uint32_t status, const char *expected, const char *label) {
    forebay_report failed = SPISOR_INIT(forebay_report);
    failed.kind = FOREBAY_REPORT_FAILURE;
    failed.status = status;
    failed.now = NOW;
    told first = step_of(&began, 1, NULL, NULL);
    told next = step_of(&now, 1, first.walk, &failed);
    expect_text(next.step, expected, label);
    routing()->release_walk(NULL, next.walk);
    routing()->release_walk(NULL, first.walk);
}

/** The login is the user's own, so a prompt that runs never reaches it once they took it out of the map. */
static void a_login_taken_out_of_the_map_gets_nothing_of_a_prompt_that_runs(void) {
    expect_followed(asking(OWN_LAST, 2), asking(&BETA, 1), 529, "reply 529 of 3|", "the login taken out behind a provider");
    expect_followed(asking(OWN_FIRST, 2), asking(&OWN, 1), 529, "own's answer", "the provider taken out behind the login");
    expect_followed(asking(&BETA, 1), asking(OWN_LAST, 2), 529, "own", "the login put behind a provider");
}

/** What a target failed with says more than why the login behind it was passed over, and comes first. */
static void a_failure_is_told_before_what_the_window_lacks(void) {
    scenario asked = asking(OWN_LAST, 2);
    asked.login = &PLACEHOLDER;
    forebay_report thrown = SPISOR_INIT(forebay_report);
    thrown.kind = FOREBAY_REPORT_THROWN;
    thrown.message = "it could not be reached";
    told first = step_of(&asked, 1, NULL, NULL);
    told next = step_of(&asked, 1, first.walk, &thrown);
    expect_text(next.step,
                "reply 502 of 1|no chain entry could serve the request: it could not be reached; your own login was passed over, as "
                "this window was opened without it",
                "the provider's failure first");
    routing()->release_walk(NULL, next.walk);
    routing()->release_walk(NULL, first.walk);
}

/** The line names the login the map holds, so it is told only while the map still does. */
static void a_login_taken_out_of_the_map_is_told_of_no_more(void) {
    scenario began = asking(OWN_BETWEEN + 1, 2);
    began.login = &PLACEHOLDER;
    scenario now = asking(OWN_BETWEEN, 1);
    now.login = &PLACEHOLDER;
    static const char *const BOTH[2] = {"alpha", "beta"};
    now.running = BOTH;
    forebay_report failed = SPISOR_INIT(forebay_report);
    failed.kind = FOREBAY_REPORT_FAILURE;
    failed.status = 503;
    failed.now = NOW;
    told first = step_of(&began, 1, NULL, NULL);
    told next = step_of(&now, 1, first.walk, &failed);
    expect_text(next.step, "provider alpha alpha-large", "the target put there answers");
    expect_text(next.notice, "", "with no word of the login");
    routing()->release_walk(NULL, next.walk);
    routing()->release_walk(NULL, first.walk);
}

static void a_window_opened_without_the_login_is_told_who_answers(void) {
    const char *line = "forebay: This window was opened without your Claude login. Open a new one to use it; until then beta-large answers.";
    scenario asked = asking(OWN_FIRST, 2);
    asked.login = &PLACEHOLDER;
    told answer = step_of(&asked, 1, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "the next target answers");
    expect_text(answer.notice, line, "a window with the placeholder alone");
    routing()->release_walk(NULL, answer.walk);
    asked.login = &LOGIN;
    asked.model = "large";
    answer = step_of(&asked, 1, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "the slot's name is no model of the login's");
    expect_text(answer.notice, line, "a window that asks by the slot's name");
    routing()->release_walk(NULL, answer.walk);
    asked.model = "other-large";
    answer = step_of(&asked, 1, NULL, NULL);
    expect_text(answer.notice, "", "a model that is none of the login's in any window");
    routing()->release_walk(NULL, answer.walk);
    asked = asking(OWN_LAST, 2);
    asked.login = NULL;
    answer = step_of(&asked, 1, NULL, NULL);
    expect_text(answer.notice, "", "a provider that comes first anyway");
    routing()->release_walk(NULL, answer.walk);
}

/** What a provider that runs answers the tiers with when nobody chose it. */
static const forebay_assignment DERIVED = {"beta", "beta-large", "Beta Large", 1};
static const forebay_assignment WHY = {"", "/settings.json cannot be read", NULL, 0};
static const forebay_catalog_model OFFERED[2] = {{"beta-large", "Beta Large", 1, 1, 1, 1, 0, NULL, 0}, {OWN_MODEL, "Beta's Own", 1, 1, 1, 1, 0, NULL, 0}};
static const forebay_catalog_provider BETAS = {"beta", OFFERED, 2, 0, NULL, 0, NULL};
static const forebay_slot NOTHING[1] = {{"$routing.unchosen", NULL, 0}};
static const forebay_slot NOTHING_BESIDE_OFFERS[3] = {{"large", &DERIVED, 1}, {"default", &DERIVED, 1}, {"$routing.unchosen", NULL, 0}};
static const forebay_slot IN_DOUBT[2] = {{"large", &DERIVED, 1}, {"$routing.unchosen", &WHY, 1}};
static const forebay_slot UNREADABLE[1] = {{"$routing.unreadable", &WHY, 1}};
static const forebay_planned_provider PLANNED_BETA = {"beta", 0, 1, 0, 0, 0, "it is starting"};

static forebay_session_plan beta_is_starting(void) {
    forebay_session_plan plan = SPISOR_INIT(forebay_session_plan);
    plan.providers = &PLANNED_BETA;
    plan.provider_count = 1;
    return plan;
}

static void expect_among(scenario asked, surroundings around, const char *expected, const char *label) {
    told answer = step_among(&asked, &around, 1, NULL, NULL);
    expect_text(answer.step, expected, label);
    routing()->release_walk(NULL, answer.walk);
}

/** What answers `asked` in each session that has a provider while nothing is chosen. */
static void expect_in_every_session(scenario asked, const char *expected, const char *label) {
    forebay_session_plan starting = beta_is_starting();
    char named[160];
    scenario away = asked;
    away.is_beta_running = 0;
    snprintf(named, sizeof named, "%s, the provider running with models", label);
    expect_among(asked, (surroundings){NOTHING_BESIDE_OFFERS, 3, NULL, &BETAS}, expected, named);
    snprintf(named, sizeof named, "%s, the provider running without any", label);
    expect_among(asked, (surroundings){NOTHING, 1, NULL, NULL}, expected, named);
    snprintf(named, sizeof named, "%s, the provider still starting", label);
    expect_among(away, (surroundings){NOTHING, 1, &starting, NULL}, expected, named);
}

static void with_nothing_chosen_the_login_answers_whoever_runs(void) {
    static const char *const OWN_ONES[2] = {OWN_MODEL, "acme-small-2"};
    static const char *const MIXED[2] = {OWN_MODEL, "beta-large"};
    scenario asked = asking(NULL, 0);
    expect_in_every_session(asked, "own", "a message");
    asked.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect_in_every_session(asked, "own", "a count");
    asked.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    expect_in_every_session(asked, "pass", "a lookup");
    asked.model = "beta-large";
    expect_in_every_session(asked, "here", "a provider's model in what the proxy cannot read");
    asked.model = NULL;
    expect_in_every_session(asked, "here", "a prompt that cannot be read and names no model");
    asked.has_body = 0;
    expect_in_every_session(asked, "pass", "a listing");
    asked.has_body = 1;
    asked.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    asked.models = OWN_ONES;
    asked.model_count = 2;
    expect_in_every_session(asked, "pass", "a batch of its models");
    asked.models = MIXED;
    expect_in_every_session(asked,
                            "reply 400 of 5|a batch, and any other request but /v1/messages, goes to your own login alone, and beta-large is "
                            "none of its models: leave it out or send it to /v1/messages",
                            "a batch with a provider's model");
    asked.model_count = 0;
    expect_in_every_session(asked,
                            "reply 400 of 5|it cannot be told which models this request asks for, so it is not sent on: name a model in it, "
                            "or in each of its requests",
                            "a prompt that names no model");
}

static void with_nothing_chosen_a_provider_gets_nothing_a_window_asks_it_by_name(void) {
    scenario asked = asking(NULL, 0);
    asked.model = "beta-large";
    expect_in_every_session(asked,
                            "reply 503 of 2|no model is chosen, so your Claude login answers, and beta-large is none of its models: pick one of "
                            "them in the application's own list, then send the prompt again",
                            "a provider's model");
}

/** A provider's name may begin like the login's own models, which its full id is none of. */
static void a_full_id_that_reads_like_the_logins_models_is_not_sent_to_it(void) {
    static const forebay_assignment left[1] = {{"acme-login", "large-9", NULL, 0}};
    static const forebay_slot slots[2] = {{"$routing.unchosen", NULL, 0}, {"$routing.gone", left, 1}};
    scenario asked = asking(NULL, 0);
    forebay_own_service own = own_service_of(&asked);
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    profile.native_model_pattern = "^acme-";
    argument.providers = RUNNING;
    argument.provider_count = 1;
    argument.profile = &profile;
    argument.slots = slots;
    argument.slot_count = 2;
    argument.model = "acme-login:large-9";
    argument.refreshed = 1;
    argument.operation = FOREBAY_OPERATION_MESSAGE;
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/settings.json";
    argument.session = &NO_PLAN;
    argument.own_service = &own;
    told answer = step_with(&argument);
    expect_text(answer.step, "reply 503 of 2|no model is chosen, so your Claude login answers, and acme-login:large-9 is none of its models: "
                "pick one of them in the application's own list, then send the prompt again", "a full id");
}

/** A window opened while a tier was set goes on asking by its name, which no other pick changes. */
static void a_tiers_name_is_no_pick_while_it_is_no_slot(void) {
    static const char *const TIERS[1] = {"swift"};
    static const forebay_slot unchosen = {"$routing.unchosen", NULL, 0};
    static const forebay_assignment copied[1] = {{NULL, NULL, NULL, 1}};
    static const forebay_slot own_default = {"default", copied, 1};
    scenario asked = asking(NULL, 0);
    forebay_own_service own = own_service_of(&asked);
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    profile.native_model_pattern = "^acme-";
    profile.tier_order = TIERS;
    profile.tier_order_count = 1;
    argument.providers = RUNNING;
    argument.provider_count = 1;
    argument.profile = &profile;
    argument.slots = &unchosen;
    argument.slot_count = 1;
    argument.model = "swift";
    argument.refreshed = 1;
    argument.operation = FOREBAY_OPERATION_MESSAGE;
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/settings.json";
    argument.session = &NO_PLAN;
    argument.own_service = &own;
    told answer = step_with(&argument);
    expect_text(answer.step, "reply 503 of 2|no model is chosen, so your Claude login answers, and swift is none of its models: open a new "
                             "window, or choose a model in routing.modelMap of /settings.json, then send the prompt again", "nothing chosen");
    argument.slots = &own_default;
    answer = step_with(&argument);
    expect_text(answer.step, "reply 503 of 2|swift goes to your own login, but this window was opened without it: open a new window, or map the "
                             "model to another target in routing.modelMap of /settings.json, then send the prompt again", "the login first");
}

static void with_nothing_chosen_and_no_login_nothing_is_sent(void) {
    const char *refused = "reply 503 of 2|no model is chosen, and this window was opened without your Claude login: choose a model in "
                          "routing.modelMap of /settings.json, then send the prompt again, or sign in and open a new window";
    static const char *const OWN_ONES[1] = {OWN_MODEL};
    scenario asked = asking(NULL, 0);
    asked.login = &PLACEHOLDER;
    expect_in_every_session(asked, refused, "a message");
    asked.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect_in_every_session(asked, refused, "a count");
    asked.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    asked.models = OWN_ONES;
    asked.model_count = 1;
    expect_in_every_session(asked, refused, "a batch");
    asked.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    expect_in_every_session(asked, "here", "a lookup");
}

static void a_session_without_any_provider_is_as_without_the_proxy(void) {
    scenario asked = asking(NULL, 0);
    asked.is_beta_running = 0;
    expect_among(asked, (surroundings){NOTHING, 1, NULL, NULL}, "session", "the session is asked first");
    expect_among(asked, (surroundings){NOTHING, 1, &NO_PLAN, NULL}, "pass", "no provider there");
    asked.login = &PLACEHOLDER;
    expect_among(asked, (surroundings){NOTHING, 1, &NO_PLAN, NULL}, "pass", "nor a login, which the service itself asks for");
    asked.login = &LOGIN;
    expect_among(asked, (surroundings){IN_DOUBT + 1, 1, &NO_PLAN, NULL}, "pass", "settings that cannot be read, meant for nobody else");
    expect_among(asked, (surroundings){UNREADABLE, 1, &NO_PLAN, NULL}, "pass", "a damaged map, meant for nobody else");
}

/** The user may just have chosen a provider, so what cannot be read is never taken for no choice. */
static void a_choice_that_cannot_be_read_is_no_missing_one(void) {
    const char *refused = "reply 503 of 2|no request is routed, since /settings.json cannot be read: repair it in /settings.json, then send "
                          "the prompt again";
    const char *doubted = "reply 503 of 2|nothing was sent: /settings.json cannot be read. The interface, which host-cli ui opens, shows it "
                          "too; then send the prompt again";
    forebay_session_plan starting = beta_is_starting();
    static const forebay_planned_provider NEXT_BETA = {"beta", 0, 0, 1, 0, 0, "it was enabled since"};
    forebay_session_plan enabled_since = starting;
    enabled_since.providers = &NEXT_BETA;
    const uint32_t operations[] = {FOREBAY_OPERATION_MESSAGE, FOREBAY_OPERATION_COUNT_TOKENS, FOREBAY_OPERATION_OTHER_PROMPT};
    for (size_t index = 0; index < sizeof operations / sizeof operations[0]; index++) {
        scenario asked = asking(NULL, 0);
        asked.operation = operations[index];
        expect_among(asked, (surroundings){IN_DOUBT, 2, NULL, &BETAS}, doubted, "settings in doubt beside a provider that runs");
        expect_among(asked, (surroundings){UNREADABLE, 1, NULL, NULL}, refused, "a damaged map beside a provider that runs");
        asked.is_beta_running = 0;
        expect_among(asked, (surroundings){IN_DOUBT + 1, 1, &starting, NULL}, doubted, "settings in doubt beside one that starts");
        expect_among(asked, (surroundings){IN_DOUBT + 1, 1, &enabled_since, NULL}, doubted, "settings in doubt beside one enabled since");
    }
}

static void a_host_that_cannot_send_there_goes_on_as_before(void) {
    scenario asked = asking(NULL, 0);
    surroundings around = {NOTHING_BESIDE_OFFERS, 3, NULL, &BETAS};
    told answer = step_among(&asked, &around, 0, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "nothing chosen in another application");
    routing()->release_walk(NULL, answer.walk);
    around = (surroundings){IN_DOUBT, 2, NULL, &BETAS};
    answer = step_among(&asked, &around, 0, NULL, NULL);
    expect_text(answer.step, "provider beta beta-large", "nor what is in doubt there");
    routing()->release_walk(NULL, answer.walk);
}

/** One step with a model chosen or none, then the next of the same request after `report`. */
static told after_a_change(surroundings before, surroundings since, const forebay_report *report, const char *began, const char *label) {
    scenario asked = asking(NULL, 0);
    told first = step_among(&asked, &before, 1, NULL, NULL);
    expect_text(first.step, began, label);
    told next = step_among(&asked, &since, 1, first.walk, report);
    routing()->release_walk(NULL, first.walk);
    return next;
}

static void a_choice_taken_back_sends_no_running_prompt_to_the_login(void) {
    static const forebay_slot CHOSEN[1] = {{"large", &BETA, 1}};
    const surroundings chosen = {CHOSEN, 1, NULL, NULL};
    const surroundings nothing = {NOTHING_BESIDE_OFFERS, 3, NULL, NULL};
    const surroundings doubt = {IN_DOUBT, 2, NULL, NULL};
    const uint32_t statuses[] = {401, 403, 429, 500, 503, 529};
    static const forebay_pair REPEAT = {"X-Should-Retry", "true"};
    forebay_report report = SPISOR_INIT(forebay_report);
    report.kind = FOREBAY_REPORT_FAILURE;
    report.now = NOW;
    report.headers = &REPEAT;
    report.header_count = 1;
    for (size_t index = 0; index < sizeof statuses / sizeof statuses[0]; index++) {
        report.status = statuses[index];
        const surroundings later[] = {nothing, doubt};
        for (size_t change = 0; change < 2; change++) {
            told next = after_a_change(chosen, later[change], &report, "provider beta beta-large", "a chosen provider asked");
            if (strncmp(next.step, "own", 3) == 0 || strcmp(next.step, "pass") == 0) {
                support_failf("a choice taken back", "a prompt %u ended at the provider went on as \"%s\"", report.status, next.step);
            }
            if (!next.is_final) {
                support_failf("a choice taken back", "the client may repeat what %u ended at the provider: \"%s\"", report.status, next.step);
            }
            routing()->release_walk(NULL, next.walk);
        }
    }
    report.status = 410;
    told gone = after_a_change(chosen, nothing, &report, "provider beta beta-large", "a chosen provider asked");
    expect_text(gone.step, "refresh", "a model that is no more");
    routing()->release_walk(NULL, gone.walk);
    report.status = 529;
    told unchanged = after_a_change(chosen, chosen, &report, "provider beta beta-large", "a chosen provider asked");
    if (unchanged.is_final) {
        support_fail("a choice that stands", "the client may not repeat what the provider failed at");
    }
    routing()->release_walk(NULL, unchanged.walk);
    told still = after_a_change(nothing, nothing, &report, "own", "nothing chosen");
    expect_text(still.step, "own's answer", "the login's failure is the client's");
    routing()->release_walk(NULL, still.walk);
    told since = after_a_change(nothing, chosen, &report, "own", "nothing chosen");
    expect_text(since.step, "provider beta beta-large", "a model chosen meanwhile may answer");
    routing()->release_walk(NULL, since.walk);
}

int main(void) {
    with_nothing_chosen_the_login_answers_whoever_runs();
    with_nothing_chosen_a_provider_gets_nothing_a_window_asks_it_by_name();
    a_full_id_that_reads_like_the_logins_models_is_not_sent_to_it();
    a_tiers_name_is_no_pick_while_it_is_no_slot();
    with_nothing_chosen_and_no_login_nothing_is_sent();
    a_session_without_any_provider_is_as_without_the_proxy();
    a_choice_that_cannot_be_read_is_no_missing_one();
    a_host_that_cannot_send_there_goes_on_as_before();
    a_choice_taken_back_sends_no_running_prompt_to_the_login();
    a_login_taken_out_of_the_map_gets_nothing_of_a_prompt_that_runs();
    a_window_opened_without_the_login_is_told_who_answers();
    a_failure_is_told_before_what_the_window_lacks();
    a_login_taken_out_of_the_map_is_told_of_no_more();
    a_providers_model_behind_the_login_leads_no_other_name_to_it();
    a_reply_measured_for_the_applications_own_model_is_lowered();
    the_chain_is_followed_in_the_users_order();
    what_the_user_did_not_set_never_reaches_it();
    a_login_is_needed_and_told_from_the_placeholder();
    only_a_model_of_the_applications_own_is_sent_there();
    a_host_that_cannot_send_there_passes_it_over();
    what_falls_over_and_what_is_the_clients();
    a_refused_login_is_its_clients_to_renew_first();
    a_call_that_stands_in_for_a_provider_that_is_away_lets_it_join();
    a_limit_is_remembered_and_waited_out();
    the_user_is_told_who_answered();
    tokens_are_counted_by_whoever_would_answer();
    a_batch_goes_there_when_every_model_in_it_does();
    a_lookup_goes_where_its_model_goes_first();
    return support_summary("routing_own_login_test");
}

#include "support.h"

#include "forebay/routing.h"
#include "kept_servers.h"
#include "routing_blocks.h"
#include "spisor/lock.h"

#include <time.h>
#include "spisor/definition.h"

/**
 * @file
 * A model asked for by its own id stays with the provider that served it last, across restarts: each step here is a first one of a
 * session of its own over one file, unless it goes on with a walk, and is told in one text by its words, its log and its notices.
 */

#define MODEL "my-large"
#define ALPHA "{\"alpha\":{\"models\":{\"my-large\":{}}}}"
#define BETA "{\"beta\":{\"models\":{\"my-large\":{}}}}"
#define BOTH "{\"alpha\":{\"models\":{\"my-large\":{}}},\"beta\":{\"models\":{\"my-large\":{}}}}"
#define ALPHA_WITHOUT_IT "{\"alpha\":{\"models\":{\"other\":{}}},\"beta\":{\"models\":{\"my-large\":{}}}}"
#define IN_A_SLOT "{\"large\":[{\"provider\":\"beta\",\"model\":\"my-large\",\"name\":\"\",\"derived\":false}]}"
#define IN_TWO_SLOTS                                                                                     \
    "{\"large\":[{\"provider\":\"alpha\",\"model\":\"my-large\",\"name\":\"\",\"derived\":false}],"        \
    "\"small\":[{\"provider\":\"beta\",\"model\":\"my-large\",\"name\":\"\",\"derived\":false}]}"
#define NAMED_LATE(state) "{\"$routing.unanswered\":[{\"provider\":\"\",\"model\":\"" state "\",\"derived\":false}]}"
#define NAMED_FAILED "{\"$routing.unanswered\":[]}"

#define CALLS(provider) "call " provider
#define REFUSED(wrong, way) \
    "reply 503 " wrong ", and it served my-large last, so nothing was sent to beta, which offers it too: " way \
    ", or switch alpha off in the interface, which host-cli ui opens"
#define EITHER(where)                                                                                    \
    "reply 503 my-large is " where " more than one provider: pick alpha:my-large or beta:my-large with /pick, then send the prompt " \
    "again" FINAL
#define UNSURE " {9 forebay: Another provider may offer this model too: alpha answers my-large. One provider has not said which models it serves.}"
#define START_AGAIN "close every window and start again"
#define FINAL " [final]"
#define CHANGED                                                                                                  \
    " {5 forebay: The provider of a model changed: beta answers my-large now, which alpha answered before. Put the model in " \
    "a slot of the model map to keep it at one.}"

static const forebay_planned_provider STOPPED[] = {{"alpha", 0, 0, 0, 0, 0, "it stopped"}, {"beta", 1, 0, 0, 0, 0, "it runs"}};
static const forebay_planned_provider UNNAMED[] = {{"acme-login", 0, 0, 0, 0, 0, "it stopped"}, {"beta", 1, 0, 0, 0, 0, "it runs"}};
static const forebay_planned_provider STARTING[] = {{"alpha", 0, 1, 0, 0, 0, "it starts"}};
static const forebay_planned_provider SERVING[] = {{"alpha", 1, 0, 0, 0, 0, "it runs"}};
static const forebay_planned_provider ENABLED_LATE[] = {{"alpha", 0, 0, 1, 0, 0, "it was enabled since"}};
static const forebay_planned_provider SWITCHED_OFF[] = {{"alpha", 1, 0, 0, 1, 0, "it is switched off"}};
static const forebay_planned_provider OFF_BESIDE_STOPPED[] = {{"alpha", 1, 0, 0, 1, 0, "it is off"}, {"alpha", 0, 0, 0, 0, 0, "it stopped"}};
static const forebay_planned_provider DISABLED[] = {{"alpha", 0, 0, 0, 0, 1, "it was disabled"}};
static const forebay_planned_provider REMOVED[] = {{"beta", 1, 0, 0, 0, 0, "it runs"}};

/**
 * What a step is asked over; a plan of no provider is a known one unless `unknown` says why it is not, and every provider of the
 * catalog runs but the one that is `down`.
 */
typedef struct scenario {
    const char *file;
    const char *catalog;
    const char *slots;
    const char *model;
    const forebay_planned_provider *plan;
    size_t plan_count;
    const char *unknown;
    uint32_t operation;
    uint32_t takes_model_id;
    int is_unasked;
    const char *down;
} scenario;

#define PLAN(array) .plan = array, .plan_count = sizeof array / sizeof *(array)

static char told[4096];
/** Why what the last step learned was not kept, empty when it was. */
static char logged[1024];

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static void tell(const char *format, const char *text, unsigned number) {
    size_t length = strlen(told);
    snprintf(told + length, sizeof told - length, format, number, text);
}

static void tell_step(const forebay_step_answer *answer) {
    told[0] = '\0';
    if (answer->kind == FOREBAY_STEP_CALL_PROVIDER) {
        tell("%.0ucall %s", answer->provider, 0);
    } else if (answer->kind == FOREBAY_STEP_REPLY) {
        tell("reply %u %s", answer->message, answer->status);
        tell("%.0u%s", answer->header_count > 0 ? FINAL : "", 0);
    } else {
        tell("step %u%s", "", answer->kind);
    }
    for (size_t index = 0; index < answer->notice_count; index++) {
        tell(" {%u %s}", answer->notices[index].text, answer->notices[index].kind);
    }
}

/** The step's answer in `told`, and its walk, NULL for none, of a host that starts for this step and keeps what it learned. */
static forebay_walk *step_over(const scenario *asked, const forebay_walk *walk, const forebay_report *report) {
    forebay_session_plan plan = SPISOR_INIT(forebay_session_plan);
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    cJSON *catalog = cJSON_Parse(asked->catalog);
    cJSON *slots = cJSON_Parse(asked->slots == NULL ? "{}" : asked->slots);
    const char *names[2];
    const cJSON *provider = NULL;
    profile.native_model_pattern = "^acme-";
    profile.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_routing_profile, unserved_model_pattern);
    cJSON_ArrayForEach(provider, catalog) {
        if (asked->down == NULL || strcmp(asked->down, provider->string) != 0) {
            names[argument.provider_count++] = provider->string;
        }
    }
    plan.providers = asked->plan;
    plan.provider_count = asked->plan_count;
    plan.unknown = asked->unknown;
    argument.providers = names;
    argument.profile = &profile;
    argument.slots = routing_slots_of(slots, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog, &argument.catalog_count);
    argument.model = asked->model == NULL ? MODEL : asked->model;
    argument.operation = asked->operation;
    argument.interface_command = "host-cli ui";
    argument.pick_model = "/pick";
    argument.takes_model_id = asked->takes_model_id;
    argument.servers = servers_from(asked->file);
    argument.servers_awaited = 1;
    argument.session = asked->is_unasked ? NULL : &plan;
    argument.refreshed = report == NULL;
    argument.walk = walk;
    argument.report = report;
    spisor_status status = routing()->step(NULL, &argument, &answer, &refusal);
    tell_step(&answer);
    logged[0] = '\0';
    if (argument.servers != NULL) {
        keep_servers_in(argument.servers, asked->file, logged, sizeof logged);
    }
    routing()->release_servers(NULL, argument.servers);
    if (status != SPISOR_OK) {
        snprintf(told, sizeof told, "status %d %s", (int)status, refusal.detail == NULL ? "" : refusal.detail);
    }
    forebay_walk *next = answer.walk;
    routing()->release_step_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
    cJSON_Delete(catalog);
    cJSON_Delete(slots);
    routing_blocks_release();
    return next;
}

static void expect(const scenario *asked, const char *expected, const char *label) {
    routing()->release_walk(NULL, step_over(asked, NULL, NULL));
    if (strcmp(told, expected) != 0) {
        support_failf(label, "\n  expected %s\n  answer   %s", expected, told);
    }
}

static void answer_with(const scenario *asked, uint32_t kind, const char *plugin) {
    forebay_report report = SPISOR_INIT(forebay_report);
    forebay_walk *walk = step_over(asked, NULL, NULL);
    report.kind = kind;
    report.plugin = plugin;
    if (walk == NULL) {
        support_fail("a provider to answer", told);
        return;
    }
    routing()->release_walk(NULL, step_over(asked, walk, &report));
    routing()->release_walk(NULL, walk);
}

/** A file in a folder that is not there yet. */
static char *new_file(void) {
    char *folder = support_scratch();
    char *file = support_join3(folder, "plugin", "served.json");
    free(folder);
    return file;
}

/** The file after a session in which alpha, the plugin acme-login, alone offered the model and answered it. */
static char *served_by_alpha(void) {
    char *file = new_file();
    scenario before = {.file = file, .catalog = ALPHA, PLAN(SERVING)};
    answer_with(&before, FOREBAY_REPORT_STREAMED, "acme-login");
    return file;
}

/** The user chose alpha for it by picking what alpha alone offered, and never chose beta. */
static void after_a_restart_a_plain_id_waits_for_the_provider_that_served_it(void) {
    char *file = served_by_alpha();
    scenario restarted = {.file = file, .catalog = BETA, PLAN(STOPPED)};
    expect(&restarted, REFUSED("the provider alpha is not running, as it stopped", START_AGAIN) FINAL, "after a restart");
    restarted.takes_model_id = 1;
    expect(&restarted, REFUSED("the provider alpha is not running, as it stopped", "pick beta:my-large with /pick, or " START_AGAIN) FINAL,
           "where a full id may be typed");
    restarted.model = "beta:my-large";
    expect(&restarted, CALLS("beta"), "the other one by its full id");
    restarted.model = NULL;
    restarted.catalog = ALPHA;
    expect(&restarted, CALLS("alpha"), "alpha is back");
    free(file);
}

/** One that has not answered since the restart has no name yet, so the session tells of its plugin. */
static void a_provider_without_a_name_is_known_by_its_plugin(void) {
    char *file = served_by_alpha();
    scenario restarted = {.file = file, .catalog = BETA, PLAN(UNNAMED)};
    expect(&restarted, REFUSED("the provider alpha is not running, as it stopped", START_AGAIN) FINAL, "by its plugin");
    free(file);
}

static void how_the_provider_stands_is_told_with_what_ends_it(void) {
    char *file = served_by_alpha();
    scenario starting = {.file = file, .catalog = BETA, PLAN(STARTING)};
    scenario serving = {.file = file, .catalog = BETA, PLAN(SERVING)};
    scenario late = {.file = file, .catalog = BETA, PLAN(ENABLED_LATE)};
    scenario unknown = {.file = file, .catalog = BETA, .unknown = "its file is cut short"};
    expect(&starting, REFUSED("the provider alpha is not there yet, as it starts", "try again shortly"), "starting");
    expect(&serving, REFUSED("the provider alpha is not there yet", "try again shortly"), "serving and not offered yet");
    serving.slots = NAMED_LATE("late");
    expect(&serving, REFUSED("the provider alpha has not answered yet which models it serves", "try again shortly"), "asked now");
    serving.slots = NAMED_LATE("silent");
    expect(&serving, REFUSED("the provider alpha has not answered which models it serves", START_AGAIN) FINAL, "silent");
    serving.slots = NAMED_FAILED;
    expect(&serving, REFUSED("the provider alpha has not answered which models it serves", START_AGAIN) FINAL, "failed");
    expect(&late, REFUSED("the provider alpha is not running, as it was enabled since", START_AGAIN) FINAL, "enabled since");
    expect(&unknown, REFUSED("it cannot be told whether the provider alpha runs, as its file is cut short", START_AGAIN) FINAL, "unknown");
    unknown.is_unasked = 1;
    expect(&unknown, "step 9", "the session not asked for");
    free(file);
}

/** Nothing brings such a provider back, so the model is the other one's from then on, which is told once. */
static void a_provider_the_user_took_away_holds_nothing(void) {
    static const scenario AWAY[] = {{.catalog = BETA, PLAN(SWITCHED_OFF)}, {.catalog = BETA, PLAN(DISABLED)},
                                   {.catalog = BETA, PLAN(REMOVED)}, {.catalog = ALPHA_WITHOUT_IT, PLAN(SERVING)}};
    for (size_t index = 0; index < sizeof AWAY / sizeof *AWAY; index++) {
        char *file = served_by_alpha();
        scenario away = AWAY[index];
        away.file = file;
        expect(&away, CALLS("beta") CHANGED, "taken away");
        expect(&away, CALLS("beta") CHANGED, "taken away, and beta has not answered");
        answer_with(&away, FOREBAY_REPORT_RESPONSE, "beta-login");
        expect(&away, CALLS("beta"), "beta has answered");
        free(file);
    }
    char *file = served_by_alpha();
    scenario twice = {.file = file, .catalog = BETA, PLAN(OFF_BESIDE_STOPPED)};
    expect(&twice, REFUSED("the provider alpha is not running, as it stopped", START_AGAIN) FINAL, "one of two of the name is off");
    free(file);
}

static void what_names_its_provider_or_sends_no_prompt_is_not_held(void) {
    char *file = served_by_alpha();
    scenario slotted = {.file = file, .catalog = BETA, .slots = IN_A_SLOT, PLAN(STOPPED)};
    scenario counted = {.file = file, .catalog = BETA, .operation = FOREBAY_OPERATION_COUNT_TOKENS, PLAN(STOPPED)};
    scenario nowhere = {.catalog = BETA, PLAN(STOPPED)};
    expect(&slotted, CALLS("beta"), "in a slot");
    expect(&counted, "step 7", "a count");
    expect(&nowhere, CALLS("beta"), "a host that keeps nothing");
    free(file);
}

/** The one the user has been answered by is known, so another one that comes to offer the id takes nothing from it. */
static void of_two_that_offer_an_id_the_one_that_served_it_answers(void) {
    char *file = served_by_alpha();
    char *none = new_file();
    char *gone = served_by_alpha();
    support_write(gone, "{\"format\":1,\"served\":{\"my-large\":{\"provider\":\"gamma\",\"at\":0}}}");
    scenario both = {.file = file, .catalog = BOTH, PLAN(SERVING)};
    expect(&both, CALLS("alpha"), "the one that served it");
    both.slots = NAMED_LATE("late");
    expect(&both, CALLS("alpha") UNSURE, "while a third has not answered");
    both.catalog = ALPHA;
    expect(&both, CALLS("alpha") UNSURE, "while a second has not answered");
    both.catalog = BOTH;
    both.slots = IN_A_SLOT;
    expect(&both, CALLS("beta"), "the user's slot goes before");
    both.slots = IN_TWO_SLOTS;
    expect(&both, EITHER("in your slots at"), "two slots of the user's");
    both.slots = NULL;
    both.down = "alpha";
    expect(&both, EITHER("offered by"), "the one that served it does not run");
    both.down = NULL;
    both.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    expect(&both, "step 7", "a count");
    both.operation = 0;
    both.file = none;
    expect(&both, EITHER("offered by"), "no record");
    both.file = gone;
    expect(&both, EITHER("offered by"), "a record of one that does not offer it");
    both.file = NULL;
    expect(&both, EITHER("offered by"), "a host that keeps nothing");
    free(gone);
    free(none);
    free(file);
}

static void what_the_one_of_two_answers_is_kept_and_its_failure_is_the_clients(void) {
    char *file = served_by_alpha();
    char *before = support_read_text(file);
    scenario both = {.file = file, .catalog = BOTH, PLAN(SERVING)};
    forebay_report failed = SPISOR_INIT(forebay_report);
    answer_with(&both, FOREBAY_REPORT_RESPONSE, "acme-login");
    char *after = support_read_text(file);
    if (strcmp(told, "step 6") != 0 || before == NULL || after == NULL || strcmp(before, after) != 0) {
        support_failf("the one of two answered", "%s, %s", told, after == NULL ? "" : after);
    }
    forebay_walk *walk = step_over(&both, NULL, NULL);
    failed.kind = FOREBAY_REPORT_THROWN;
    failed.message = "it went away";
    routing()->release_walk(NULL, step_over(&both, walk, &failed));
    routing()->release_walk(NULL, walk);
    if (strcmp(told, "reply 502 no chain entry could serve the request: it went away") != 0) {
        support_fail("the one of two failed", told);
    }
    free(after);
    free(before);
    free(file);
}

/** Only what answered the id itself is kept, so neither a slot nor a full id, nor a call that failed, moves the model. */
static void only_an_answer_to_the_plain_id_is_kept(void) {
    char *file = served_by_alpha();
    char *before = support_read_text(file);
    scenario slotted = {.file = file, .catalog = BETA, .slots = IN_A_SLOT, PLAN(REMOVED)};
    scenario full = {.file = file, .catalog = BOTH, .model = "beta:my-large", PLAN(REMOVED)};
    scenario failed = {.file = file, .catalog = BETA, PLAN(REMOVED)};
    answer_with(&slotted, FOREBAY_REPORT_RESPONSE, NULL);
    answer_with(&full, FOREBAY_REPORT_RESPONSE, NULL);
    answer_with(&failed, FOREBAY_REPORT_THROWN, NULL);
    char *after = support_read_text(file);
    if (before == NULL || after == NULL || strcmp(before, after) != 0 || strstr(after, "acme-login") == NULL) {
        support_failf("what is kept", "\n  before %s\n  after  %s", before == NULL ? "" : before, after == NULL ? "" : after);
    }
    free(before);
    free(after);
    free(file);
}

/** The provider asked fails and leaves while another comes to offer the id, which the user never chose. */
static void a_plain_id_moves_to_no_other_provider_on_its_way(void) {
    char *file = new_file();
    scenario asked = {.file = file, .catalog = ALPHA, PLAN(SERVING)};
    forebay_report failed = SPISOR_INIT(forebay_report);
    forebay_walk *walk = step_over(&asked, NULL, NULL);
    failed.kind = FOREBAY_REPORT_THROWN;
    failed.message = "it went away";
    asked.catalog = BETA;
    routing()->release_walk(NULL, step_over(&asked, walk, &failed));
    routing()->release_walk(NULL, walk);
    if (strcmp(told, "reply 502 no chain entry could serve the request: it went away") != 0) {
        support_fail("a plain id on its way", told);
    }
    free(file);
}

/** A file that cannot be read or written never costs an answer; one a newer version wrote is left as it is. */
static void a_file_that_cannot_be_used_costs_no_answer(void) {
    static const char *const TEXTS[] = {"{\"format\":1,\"ser", "[]", "{\"format\":1,\"served\":[]}", "{\"format\":1,\"served\":{\"my-large\":7}}"};
    static const char NEWER[] = "{\"format\":2,\"served\":{\"my-large\":{\"provider\":\"alpha\"}}}";
    scenario asked = {.catalog = BETA, PLAN(STOPPED)};
    scenario restarted = {.catalog = ALPHA, PLAN(STOPPED)};
    for (size_t index = 0; index < sizeof TEXTS / sizeof *TEXTS; index++) {
        char *file = served_by_alpha();
        support_write(file, TEXTS[index]);
        asked.file = file;
        restarted.file = file;
        expect(&asked, CALLS("beta"), TEXTS[index]);
        answer_with(&asked, FOREBAY_REPORT_RESPONSE, NULL);
        char *after = support_read_text(file);
        if (after == NULL || strstr(after, "\"beta\"") == NULL) {
            support_failf(TEXTS[index], "not replaced: %s", after == NULL ? "" : after);
        }
        free(after);
        free(file);
    }
    char *file = served_by_alpha();
    support_write(file, NEWER);
    asked.file = file;
    expect(&asked, CALLS("beta"), "a newer format");
    answer_with(&asked, FOREBAY_REPORT_RESPONSE, NULL);
    char *after = support_read_text(file);
    if (strcmp(told, "step 6") != 0 || after == NULL || strcmp(after, NEWER) != 0) {
        support_failf("a newer format", "%s, %s", told, after == NULL ? "" : after);
    }
    free(after);
    asked.file = support_run_root;
    expect(&asked, CALLS("beta"), "a folder in its place");
    answer_with(&asked, FOREBAY_REPORT_RESPONSE, NULL);
    if (strcmp(told, "step 6") != 0) {
        support_fail("a folder in its place", told);
    }
    free(file);
}

/** Another process of the host that was stopped with the file's lock costs no answer to an id served as it was before. */
static void a_lock_that_is_never_given_back_holds_no_answer_up(void) {
    char *file = served_by_alpha();
    char lock_file[1024];
    char *before = support_read_text(file);
    scenario same = {.file = file, .catalog = ALPHA, PLAN(SERVING)};
    scenario moved = {.file = file, .catalog = BETA, PLAN(REMOVED)};
    char expected[1024];
    spisor_lock *held = NULL;
    snprintf(lock_file, sizeof lock_file, "%s.lock", file);
    if (spisor_lock_file(lock_file, &held) != SPISOR_OK) {
        support_fail("a lock never given back", "the test cannot take it");
    }
    time_t start = time(NULL);
    answer_with(&same, FOREBAY_REPORT_STREAMED, "acme-login");
    if (strcmp(told, "step 6") != 0 || logged[0] != '\0') {
        support_failf("served as before", "%s, %s", told, logged);
    }
    answer_with(&moved, FOREBAY_REPORT_STREAMED, "beta-login");
    snprintf(expected, sizeof expected, "the file %s is locked by another program, so which provider served a model is not kept", file);
    if (strcmp(told, "step 6") != 0 || strcmp(logged, expected) != 0) {
        support_failf("served by another", "%s, %s", told, logged);
    }
    if (difftime(time(NULL), start) > 5) {
        support_fail("a lock never given back", "the answers waited for it");
    }
    spisor_unlock(held);
    char *after = support_read_text(file);
    if (before == NULL || after == NULL || strcmp(before, after) != 0) {
        support_failf("written past the lock", "%s", after == NULL ? "" : after);
    }
    answer_with(&moved, FOREBAY_REPORT_STREAMED, "beta-login");
    expect(&moved, CALLS("beta"), "kept once the lock is free");
    free(after);
    free(before);
    free(file);
}

int main(void) {
    after_a_restart_a_plain_id_waits_for_the_provider_that_served_it();
    a_provider_without_a_name_is_known_by_its_plugin();
    how_the_provider_stands_is_told_with_what_ends_it();
    a_provider_the_user_took_away_holds_nothing();
    what_names_its_provider_or_sends_no_prompt_is_not_held();
    of_two_that_offer_an_id_the_one_that_served_it_answers();
    what_the_one_of_two_answers_is_kept_and_its_failure_is_the_clients();
    only_an_answer_to_the_plain_id_is_kept();
    a_plain_id_moves_to_no_other_provider_on_its_way();
    a_file_that_cannot_be_used_costs_no_answer();
    a_lock_that_is_never_given_back_holds_no_answer_up();
    return support_summary("routing_held_test");
}

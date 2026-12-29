#include "support.h"

#include "allocation.h"
#include "allocation_failure.h"
#include "spisor/json_allocation.h"
#include "kept_servers.h"
#include "routing_call.h"

/**
 * @file
 * Fails every allocation of every routing vector and of a first and a later step, one at a time and from that one on,
 * and requires each failure to answer OUT_OF_MEMORY with every block released and the answer empty, or, where the
 * failed allocation was not one the call needed, the answer it gives without one. A failure is never read as a
 * refusal or a malformed call. A catalog vector fails each of its calls in turn, the rest of the run unarmed.
 */

static int answers_as(const routing_call *call, const routing_answers *answers, const cJSON *expected) {
    cJSON *result = routing_result_of(call, answers);
    int same = cJSON_Compare(result, expected, 1);
    cJSON_Delete(result);
    return same;
}

/** Whether every answer and the refusal are as routing_empty_answers left them, whatever the status. */
static int answers_left_empty(const routing_answers *answers) {
    routing_answers empty;
    routing_empty_answers(&empty);
    empty.status = answers->status;
    return memcmp(&empty, answers, sizeof empty) == 0;
}

/** One failing call of a vector: 1 to go on with the next allocation, 0 once the call ran whole or failed a check. */
static int fail_vector_once(const routing_call *call, const cJSON *expected, const char *label,
                            allocation_failure_mode mode, uint64_t attempt) {
    routing_answers answers;
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    routing_make_call(call, &answers);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int answered = answers.status == SPISOR_OUT_OF_MEMORY ? answers_left_empty(&answers)
                                                          : answers_as(call, &answers, expected);
    routing_release_answers(&answers);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu answered %d, %s, leaving %lld blocks",
                      (unsigned long long)attempt, (int)answers.status, answered ? "as required" : "wrongly",
                      (long long)leaked);
        return 0;
    }
    return failed;
}

static void every_failure_of_vector(const char *path, allocation_failure_mode mode) {
    cJSON *vector = spisor_vector_read(path);
    routing_call call;
    char label[1100];
    snprintf(label, sizeof label, "%s%s", path, allocation_failure_mode_name(mode));
    if (vector == NULL || cJSON_GetObjectItemCaseSensitive(vector, "files") != NULL ||
        cJSON_GetObjectItemCaseSensitive(vector, "status") != NULL ||
        routing_operation_named(routing_text_of(vector, "function")) == ROUTING_CATALOG) {
        cJSON_Delete(vector);
        return;
    }
    const cJSON *expected = cJSON_GetObjectItemCaseSensitive(vector, "result");
    if (!routing_read_call(routing_text_of(vector, "function"), cJSON_GetObjectItemCaseSensitive(vector, "argument"),
                           &call)) {
        support_fail(label, "not a vector the definition's structs can hold");
    } else {
        uint64_t attempt = 1;
        while (attempt < 100000 && fail_vector_once(&call, expected, label, mode, attempt)) {
            attempt++;
        }
        routing_release_call(&call);
    }
    routing_blocks_release();
    cJSON_Delete(vector);
}

/** Which call of a catalog run fails, and how: `target` the event, SIZE_MAX for the open. */
typedef struct catalog_failure {
    size_t target;
    allocation_failure_mode mode;
    uint64_t attempt;
    int armed;
    int failed;
} catalog_failure;

static void arm_target(void *data, size_t event) {
    catalog_failure *failure = data;
    if (event == failure->target) {
        fail_allocation(failure->mode, failure->attempt);
        failure->armed = 1;
    }
}

static void disarm_target(void *data) {
    catalog_failure *failure = data;
    if (failure->armed) {
        failure->failed = spisor_memory_failed();
        spisor_memory_fail_at(0);
        failure->armed = 0;
    }
}

/**
 * One catalog run whose `target` call fails allocation `attempt`: 1 to go on with the next allocation, 0 once the call
 * ran whole or the run failed a check. The run makes a failed call again unarmed, so its answers must be the vector's
 * whole result, which they are only if the failed call left the catalog as it was.
 */
static int fail_catalog_once(routing_call *call, const cJSON *expected, const char *label, catalog_failure *failure) {
    routing_catalog_guard guard = {arm_target, disarm_target, failure};
    routing_answers answers;
    int64_t baseline = spisor_memory_live_blocks();
    failure->failed = 0;
    call->catalog_guard = &guard;
    routing_make_call(call, &answers);
    call->catalog_guard = NULL;
    int answered = answers_as(call, &answers, expected);
    routing_release_answers(&answers);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu of call %lld answered wrongly or left %lld blocks",
                      (unsigned long long)failure->attempt, (long long)failure->target, (long long)leaked);
        return 0;
    }
    return failure->failed;
}

static void every_failure_of_catalog(const char *path, allocation_failure_mode mode) {
    cJSON *vector = spisor_vector_read(path);
    routing_call call;
    char label[1100];
    snprintf(label, sizeof label, "%s%s", path, allocation_failure_mode_name(mode));
    if (vector == NULL || routing_operation_named(routing_text_of(vector, "function")) != ROUTING_CATALOG) {
        cJSON_Delete(vector);
        return;
    }
    const cJSON *expected = cJSON_GetObjectItemCaseSensitive(vector, "result");
    const cJSON *argument = cJSON_GetObjectItemCaseSensitive(vector, "argument");
    if (!routing_read_call("catalog", argument, &call)) {
        support_fail(label, "not a vector the definition's structs can hold");
    } else {
        size_t events = (size_t)cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(argument, "events"));
        for (size_t target = 0; target <= events; target++) {
            catalog_failure failure = {target == 0 ? SIZE_MAX : target - 1, mode, 1, 0, 0};
            while (failure.attempt < 100000 && fail_catalog_once(&call, expected, label, &failure)) {
                failure.attempt++;
            }
        }
        routing_release_call(&call);
    }
    routing_blocks_release();
    cJSON_Delete(vector);
}

static const forebay_routing_profile tiered = {sizeof(forebay_routing_profile), "source", NULL, 0, NULL, 0,
                                               "^([a-z]+)-\\d", NULL, NULL, 0, 0};

/** Reports `event` with no memory to spare, then again at `retried` with memory back, answering the second status. */
static spisor_status refused_then_reported_again(forebay_catalog_event_argument *event, double retried,
                                                 forebay_catalog_event_answer *answer, const char *label) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    start_empty(answer, sizeof *answer);
    fail_allocation(FAIL_EVERY_LATER_ALLOCATION, 1);
    spisor_status refused = routing->catalog_event(NULL, event, answer, &refusal);
    spisor_memory_fail_at(0);
    if (empty_unless_answered(refused, answer, sizeof *answer) != SPISOR_OUT_OF_MEMORY) {
        support_failf(label, "with no memory answered %d", (int)refused);
    }
    routing->release_catalog_event_answer(NULL, answer);
    routing->release_refusal(NULL, &refusal);
    start_empty(answer, sizeof *answer);
    event->now = retried;
    spisor_status status = routing->catalog_event(NULL, event, answer, &refusal);
    routing->release_refusal(NULL, &refusal);
    return status;
}

/**
 * A refused timer leaves the catalog as it was, so the host's report of it again with a fresh `now` closes the round
 * and releases its waiters, or re-sets the period, as the first report would have.
 */
static void a_refused_timer_reported_again_does_what_it_would_have(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_value settings = {.kind = SPISOR_VALUE_RECORD};
    const char *const offered[] = {"a"};
    forebay_catalog_open_argument open = SPISOR_INIT(forebay_catalog_open_argument);
    forebay_catalog_open_answer opened = SPISOR_INIT(forebay_catalog_open_answer);
    forebay_catalog_event_argument event = SPISOR_INIT(forebay_catalog_event_argument);
    forebay_catalog_event_answer answer;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int64_t baseline = spisor_memory_live_blocks();
    open.profile = &tiered;
    open.settings = &settings;
    if (routing->catalog_open(NULL, &open, &opened, &refusal) != SPISOR_OK) {
        support_fail("a refused timer", "the catalog did not open");
        routing->release_catalog_open_answer(NULL, &opened);
        routing->release_refusal(NULL, &refusal);
        return;
    }
    event.catalog = opened.catalog;
    event.kind = FOREBAY_CATALOG_READ;
    event.implementations = offered;
    event.implementation_count = 1;
    start_empty(&answer, sizeof answer);
    if (routing->catalog_event(NULL, &event, &answer, &refusal) != SPISOR_OK || answer.wait_round != 1) {
        support_fail("a refused close", "the read did not wait on round 1");
    }
    routing->release_catalog_event_answer(NULL, &answer);
    event.kind = FOREBAY_CATALOG_TIMER;
    event.timer = FOREBAY_CATALOG_ROUND_CLOSE;
    event.round = 1;
    event.now = 2000;
    spisor_status status = refused_then_reported_again(&event, 2001, &answer, "a refused close");
    if (status != SPISOR_OK || answer.released_count != 1 || answer.released[0] != 1) {
        support_failf("a refused close reported again", "answered %d releasing %zu rounds", (int)status,
                      answer.released_count);
    }
    routing->release_catalog_event_answer(NULL, &answer);
    event.timer = FOREBAY_CATALOG_PERIOD;
    event.round = 0;
    event.now = 3600000;
    status = refused_then_reported_again(&event, 3600001, &answer, "a refused period");
    if (status != SPISOR_OK || answer.ask_round != 2 || answer.timer_count != 2 ||
        answer.timers[1].kind != FOREBAY_CATALOG_PERIOD || answer.timers[1].due != 7200001) {
        support_failf("a refused period reported again", "answered %d asking round %llu", (int)status,
                      (unsigned long long)answer.ask_round);
    }
    routing->release_catalog_event_answer(NULL, &answer);
    routing->release_catalog(NULL, opened.catalog);
    routing->release_catalog_open_answer(NULL, &opened);
    routing->release_refusal(NULL, &refusal);
    if (spisor_memory_live_blocks() != baseline) {
        support_fail("a refused timer", "left blocks behind");
    }
}

static const forebay_assignment chain[] = {{"alpha", "alpha-large", "Alpha Large", 0},
                                           {"beta", "beta-large", "Beta Large", 0}};
static const forebay_slot slots[] = {{"large", chain, 2}};
static const forebay_assignment copied[] = {{"alpha", "alpha-large", "Alpha Large", 1}};
static const forebay_slot default_slots[] = {{"default", copied, 1}};
static const forebay_assignment gone[] = {{"gamma", "acme-large-1", NULL, 0}};
static const forebay_slot gone_slots[] = {{"$routing.gone", gone, 1}};
static const forebay_slot unanswered_slots[] = {{"large", chain, 2}, {"$routing.unanswered", NULL, 0}};
static const forebay_assignment past_wait[] = {{"", "silent", NULL, 0}};
static const forebay_assignment still_due[] = {{"", "late", NULL, 0}};
static const forebay_slot late_slots[] = {{"$routing.unanswered", still_due, 1}};
static const forebay_slot failed_slots[] = {{"$routing.unanswered", NULL, 0}};
static const forebay_assignment at_alpha[] = {{"alpha", "alpha-large", NULL, 0}};
static const forebay_assignment at_beta[] = {{"beta", "alpha-large", NULL, 0}};
static const forebay_slot apart_slots[] = {{"large", at_alpha, 1}, {"small", at_beta, 1}};
static const forebay_slot silent_slots[] = {{"large", chain, 2}, {"$routing.unanswered", past_wait, 1}};
static const forebay_slot unreadable_slots[] = {{"$routing.unreadable", gone, 1}};
static const char *const running[] = {"alpha", "beta"};
static const forebay_catalog_model alpha_models[] = {{"alpha-large", "Alpha Large", 0, 0, 1, 8192, 0, NULL, 0}};
static const forebay_catalog_model beta_models[] = {{"beta-large", "Beta Large", 0, 0, 0, 0, 0, NULL, 0}};
static const forebay_catalog_provider catalog[] = {{"alpha", alpha_models, 1, 0, NULL, 0, NULL},
                                                   {"beta", beta_models, 1, 0, NULL, 0, NULL}};
static const forebay_catalog_provider others[] = {{"alpha", beta_models, 1, 0, NULL, 0, NULL},
                                                  {"beta", alpha_models, 1, 0, NULL, 0, NULL}};
static const forebay_catalog_provider shared[] = {{"alpha", alpha_models, 1, 0, NULL, 0, NULL},
                                                  {"beta", alpha_models, 1, 0, NULL, 0, NULL}};
static const forebay_routing_profile profile = {sizeof(forebay_routing_profile), NULL, NULL, 0, NULL, 0, NULL, "^acme-",
                                                NULL, 0, 0};

static const forebay_planned_provider planned[] = {{"far", 0, 1, 0, 0, 0, "it is starting"},
                                                   {"near", 0, 0, 0, 0, 0, "it ended"},
                                                   {"new", 0, 0, 1, 0, 0, "enabled at noon"}};
static const forebay_planned_provider off[] = {{"far", 0, 0, 0, 1, 0, "it is switched off"}};
static const forebay_session_plan switched_off = {sizeof(forebay_session_plan), off, 1, NULL, NULL};
static const forebay_session_plan no_provider = {sizeof(forebay_session_plan), NULL, 0, NULL, NULL};
static const forebay_session_plan awaiting = {sizeof(forebay_session_plan), planned, 3, NULL, NULL};
static const forebay_session_plan given_up = {sizeof(forebay_session_plan), planned + 1, 2, NULL, NULL};
static const forebay_session_plan untold = {sizeof(forebay_session_plan), NULL, 0, "it cannot be read", NULL};

static forebay_step_argument first_step(void) {
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = running;
    argument.provider_count = 2;
    argument.profile = &profile;
    argument.slots = slots;
    argument.slot_count = 1;
    argument.catalog = catalog;
    argument.catalog_count = 2;
    argument.model = "acme-large-1";
    argument.interface_command = "host-cli ui";
    argument.settings_file = "/home/settings.json";
    argument.session = &no_provider;
    return argument;
}

/** One failing step: 1 to go on with the next allocation, 0 once it ran whole or failed a check. */
static int fail_step_once(const forebay_step_argument *argument, uint32_t whole_kind, const char *label,
                          allocation_failure_mode mode, uint64_t attempt) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_step_answer answer;
    start_empty(&answer, sizeof answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = routing->step(NULL, argument, &answer, &refusal);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int answered = empty_unless_answered(status, &answer, sizeof answer) == SPISOR_OUT_OF_MEMORY ||
                   (status == SPISOR_OK && answer.kind == whole_kind);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
    routing->release_refusal(NULL, &refusal);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu answered %d, leaving %lld blocks", (unsigned long long)attempt,
                      (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

static void every_failure_of_step(const forebay_step_argument *argument, uint32_t whole_kind, const char *name,
                                  allocation_failure_mode mode) {
    char label[160];
    snprintf(label, sizeof label, "%s%s", name, allocation_failure_mode_name(mode));
    uint64_t attempt = 1;
    while (attempt < 100000 && fail_step_once(argument, whole_kind, label, mode, attempt)) {
        attempt++;
    }
}

static forebay_report report_of(uint32_t kind, const char *message) {
    forebay_report report = SPISOR_INIT(forebay_report);
    report.kind = kind;
    report.after_bytes = kind == FOREBAY_REPORT_STREAM_FAILED ? 1u : 0u;
    report.message = message;
    report.status = kind == FOREBAY_REPORT_FAILURE ? 429u : 0u;
    return report;
}

static forebay_step_argument later_step(const forebay_walk *walk, const forebay_report *report) {
    forebay_step_argument later = first_step();
    later.walk = walk;
    later.report = report;
    return later;
}

static void every_failure_of_a_report(const forebay_walk *walk, uint32_t kind, const char *message,
                                      uint32_t whole_kind, const char *name, allocation_failure_mode mode) {
    forebay_report report = report_of(kind, message);
    forebay_step_argument later = later_step(walk, &report);
    every_failure_of_step(&later, whole_kind, name, mode);
}

/** The call made once a short limit was waited out. */
static void every_failure_after_a_wait(const forebay_step_argument *limited, allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    const forebay_report waited = report_of(FOREBAY_REPORT_WAITED, NULL);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    if (routing->step(NULL, limited, &answer, NULL) != SPISOR_OK || answer.walk == NULL) {
        support_fail("a wait", "the step answered no walk to go on with");
        return;
    }
    const forebay_step_argument later = later_step(answer.walk, &waited);
    every_failure_of_step(&later, FOREBAY_STEP_CALL_PROVIDER, "later step, waited", mode);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
}

static void every_failure_of_a_waiting_failure(const forebay_walk *walk, allocation_failure_mode mode) {
    static const forebay_pair headers[] = {{"Retry-After", "30"}, {"x-trace", "t"}};
    forebay_report report = report_of(FOREBAY_REPORT_FAILURE, NULL);
    forebay_step_argument later = later_step(walk, &report);
    report.status = 500;
    report.headers = headers;
    report.header_count = 2;
    report.has_retry_after = 1;
    report.retry_after_milliseconds = 1500;
    every_failure_of_step(&later, FOREBAY_STEP_REPLY, "later step, a failure naming its wait", mode);
    report.status = 401;
    every_failure_of_step(&later, FOREBAY_STEP_CALL_PROVIDER, "later step, a refused key", mode);
    report.status = 429;
    report.retry_after_milliseconds = 30000;
    every_failure_of_step(&later, FOREBAY_STEP_CALL_PROVIDER, "later step, a limit", mode);
    report.retry_after_milliseconds = 1500;
    every_failure_of_step(&later, FOREBAY_STEP_WAIT, "later step, a short limit", mode);
    every_failure_after_a_wait(&later, mode);
    report.status = 403;
    report.message = "{\"error\":{\"message\":\"not in your region\"}}";
    later.provider_count = 1;
    every_failure_of_step(&later, FOREBAY_STEP_REPLY, "later step, a refused request and nobody left", mode);
}

/**
 * The steps raising a notice: a switch onto an empty default and onto a default it calls, whose walk is taken after
 * its notices are filled, then, from the walk at the second entry, a fallback serving and a rate limit refusing the
 * request.
 */
static void every_failure_of_the_noticed_steps(const forebay_walk *walk, allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_step_argument picked = first_step();
    forebay_report thrown = report_of(FOREBAY_REPORT_THROWN, "boom");
    forebay_step_argument after_throw = later_step(walk, &thrown);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_step_argument unset = first_step();
    picked.model = "mystery-1";
    unset.model = "acme-small-1";
    unset.slots = default_slots;
    every_failure_of_step(&picked, FOREBAY_STEP_REFRESH_MODELS, "first step, a picked model nobody offers", mode);
    picked.refreshed = 1;
    picked.pick_model = "/pick";
    every_failure_of_step(&picked, FOREBAY_STEP_REPLY, "first step, a picked model that is gone", mode);
    picked.model = "beta-large";
    every_failure_of_step(&picked, FOREBAY_STEP_CALL_PROVIDER, "first step, a picked model behind another", mode);
    every_failure_of_step(&unset, FOREBAY_STEP_CALL_PROVIDER, "first step, a name nobody chose a model for", mode);
    if (routing->step(NULL, &after_throw, &answer, &refusal) != SPISOR_OK || answer.walk == NULL) {
        support_fail("noticed steps", "the step after a throw answered no walk");
        return;
    }
    every_failure_of_a_report(answer.walk, FOREBAY_REPORT_RESPONSE, NULL, FOREBAY_STEP_DONE,
                              "later step, a fallback serving", mode);
    every_failure_of_a_report(answer.walk, FOREBAY_REPORT_FAILURE, NULL, FOREBAY_STEP_REPLY,
                              "later step, a rate limit with no entry left", mode);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
}

/** The walk a step has to answer, NULL once it did not. */
static forebay_walk *walk_after(const forebay_step_argument *argument, const char *label) {
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    if (routing_definition()->step(NULL, argument, &answer, NULL) != SPISOR_OK || answer.walk == NULL) {
        support_fail(label, "the step answered no walk");
    }
    forebay_walk *walk = answer.walk;
    routing_definition()->release_step_answer(NULL, &answer);
    return walk;
}

/** A limited account: its provider asked for the others, the next one called, that one serving and that one limited too. */
static void every_failure_of_the_next_account(const forebay_walk *walk, allocation_failure_mode mode) {
    static const forebay_provider_account listed[] = {
        {"1", NULL, 0, 1, 61000}, {"2", NULL, 0, 1, 21000}, {"3", "acme.api-key", 1, 0, 0}};
    forebay_report limited = report_of(FOREBAY_REPORT_FAILURE, NULL);
    forebay_report accounts = report_of(FOREBAY_REPORT_ACCOUNTS, NULL);
    limited.account = "1";
    accounts.accounts = listed;
    accounts.account_count = 3;
    forebay_step_argument after_limit = later_step(walk, &limited);
    every_failure_of_step(&after_limit, FOREBAY_STEP_LIST_ACCOUNTS, "later step, a limited account", mode);
    forebay_walk *listing = walk_after(&after_limit, "a limited account");
    forebay_step_argument after_list = later_step(listing, &accounts);
    every_failure_of_step(&after_list, FOREBAY_STEP_CALL_PROVIDER, "later step, the next account", mode);
    forebay_walk *moved = walk_after(&after_list, "the next account");
    every_failure_of_a_report(moved, FOREBAY_REPORT_STREAMED, NULL, FOREBAY_STEP_DONE, "later step, an account serving", mode);
    limited.account = "3";
    forebay_step_argument after_last = later_step(moved, &limited);
    every_failure_of_step(&after_last, FOREBAY_STEP_CALL_PROVIDER, "later step, no account left", mode);
    routing_definition()->release_walk(NULL, moved);
    routing_definition()->release_walk(NULL, listing);
}

/** With no provider running: a model mapped to two, one of a provider that left, one nobody lists, and a bare session. */
static void every_failure_of_the_steps_of_the_gone(allocation_failure_mode mode) {
    forebay_step_argument mapped = first_step();
    mapped.provider_count = 0;
    mapped.catalog_count = 0;
    forebay_step_argument listed = mapped;
    listed.slots = gone_slots;
    forebay_step_argument unlisted = listed;
    unlisted.model = "other-1";
    forebay_step_argument of_two = first_step();
    of_two.slot_count = 0;
    of_two.catalog = shared;
    of_two.model = "alpha-large";
    forebay_step_argument bare = mapped;
    bare.slot_count = 0;
    every_failure_of_step(&mapped, FOREBAY_STEP_REPLY, "first step, a mapped model's providers gone", mode);
    every_failure_of_step(&listed, FOREBAY_STEP_REPLY, "first step, a listed model's provider gone", mode);
    every_failure_of_step(&unlisted, FOREBAY_STEP_REPLY, "first step, a model no gone provider listed", mode);
    every_failure_of_step(&of_two, FOREBAY_STEP_REPLY, "first step, a model two providers offer", mode);
    of_two.model = "beta:alpha-large";
    every_failure_of_step(&of_two, FOREBAY_STEP_CALL_PROVIDER, "first step, a full id", mode);
    forebay_step_argument unsure = of_two;
    unsure.model = "alpha-large";
    unsure.catalog_count = 1;
    unsure.slots = late_slots;
    unsure.slot_count = 1;
    every_failure_of_step(&unsure, FOREBAY_STEP_REFRESH_MODELS, "first step, a plain id while one is late", mode);
    unsure.refreshed = 1;
    every_failure_of_step(&unsure, FOREBAY_STEP_REPLY, "first step, a plain id once one stayed late", mode);
    unsure.takes_model_id = 1;
    every_failure_of_step(&unsure, FOREBAY_STEP_REPLY, "first step, a plain id once one stayed late, for who takes a full id", mode);
    unsure.slots = failed_slots;
    every_failure_of_step(&unsure, FOREBAY_STEP_CALL_PROVIDER, "first step, a plain id past one that failed", mode);
    of_two.model = "alpha-large";
    of_two.slots = apart_slots;
    of_two.slot_count = 2;
    every_failure_of_step(&of_two, FOREBAY_STEP_REPLY, "first step, a model of two slots at two providers", mode);
    of_two.catalog_count = 1;
    every_failure_of_step(&of_two, FOREBAY_STEP_REPLY, "first step, a model of two slots one of which does not offer it", mode);
    every_failure_of_step(&bare, FOREBAY_STEP_PASS_THROUGH, "first step, a bare session", mode);
    bare.session = NULL;
    every_failure_of_step(&bare, FOREBAY_STEP_ASK_SESSION, "first step, a session not asked for", mode);
    bare.session = &awaiting;
    every_failure_of_step(&bare, FOREBAY_STEP_REPLY, "first step, a provider that may still come", mode);
    bare.session = &given_up;
    every_failure_of_step(&bare, FOREBAY_STEP_REPLY, "first step, a provider that will not come", mode);
    bare.session = &switched_off;
    every_failure_of_step(&bare, FOREBAY_STEP_REPLY, "first step, a provider switched off", mode);
    mapped.settings_file = NULL;
    every_failure_of_step(&mapped, FOREBAY_STEP_REPLY, "first step, a mapped model's providers gone, no settings file", mode);
    bare.session = &untold;
    every_failure_of_step(&bare, FOREBAY_STEP_REPLY, "first step, a session that cannot be told", mode);
}

/** Every other way a first step refuses or answers without a call. */
static void every_failure_of_the_unrouted_steps(allocation_failure_mode mode) {
    forebay_step_argument unanswered = first_step();
    unanswered.provider_count = 0;
    unanswered.slots = unanswered_slots;
    unanswered.slot_count = 2;
    unanswered.refreshed = 1;
    forebay_step_argument silent = unanswered;
    silent.slots = silent_slots;
    forebay_step_argument unreadable = first_step();
    unreadable.slots = unreadable_slots;
    forebay_step_argument counted = first_step();
    counted.operation = FOREBAY_OPERATION_COUNT_TOKENS;
    forebay_step_argument batch = first_step();
    batch.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    forebay_step_argument listed = first_step();
    listed.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    forebay_step_argument vanished = first_step();
    vanished.catalog = others;
    vanished.refreshed = 1;
    every_failure_of_step(&vanished, FOREBAY_STEP_REPLY, "first step, chosen models that are gone", mode);
    every_failure_of_step(&unanswered, FOREBAY_STEP_REPLY, "first step, providers that have not answered", mode);
    every_failure_of_step(&silent, FOREBAY_STEP_REPLY, "first step, a provider past its wait", mode);
    every_failure_of_step(&listed, FOREBAY_STEP_ANSWER_HERE, "first step, what the proxy answers itself", mode);
    every_failure_of_step(&unreadable, FOREBAY_STEP_REPLY, "first step, an unreadable map", mode);
    every_failure_of_step(&counted, FOREBAY_STEP_ESTIMATE_TOKENS, "first step, a count of tokens", mode);
    every_failure_of_step(&batch, FOREBAY_STEP_REPLY, "first step, another prompt", mode);
}

static const forebay_assignment own_chain[] = {{NULL, NULL, NULL, 0}, {"beta", "beta-large", "Beta Large", 0}};
static const forebay_slot own_slots[] = {{"large", own_chain, 2}};
static const forebay_slot own_only_slots[] = {{"large", own_chain, 1}};
static const forebay_pair own_headers[] = {{"authorization", "Bearer the-users-own"}};
static const char *const prompt_models[] = {"acme-large-1"};

static forebay_own_service own_service(void) {
    forebay_own_service own = SPISOR_INIT(forebay_own_service);
    own.headers = own_headers;
    own.header_count = 1;
    own.placeholder_authorization = "Bearer placeholder";
    own.now = 1000;
    own.models = prompt_models;
    own.model_count = 1;
    own.has_body = 1;
    own.sign_in = "type /login";
    return own;
}

/** A model set to the application's own login: asked, limited with and without another after it, resting and missing. */
static void every_failure_of_the_own_login(allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_own_service own = own_service();
    forebay_step_argument asked = first_step();
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    asked.slots = own_slots;
    asked.own_service = &own;
    every_failure_of_step(&asked, FOREBAY_STEP_CALL_OWN_SERVICE, "first step, the own login", mode);
    if (routing->step(NULL, &asked, &answer, NULL) != SPISOR_OK || answer.walk == NULL) {
        support_fail("the own login", "its first step answered no walk");
        return;
    }
    forebay_report limited = report_of(FOREBAY_REPORT_FAILURE, NULL);
    limited.has_retry_after = 1;
    limited.retry_after_milliseconds = 5000;
    forebay_step_argument after = later_step(answer.walk, &limited);
    after.own_service = &own;
    after.slots = asked.slots;
    after.slot_count = asked.slot_count;
    every_failure_of_step(&after, FOREBAY_STEP_CALL_PROVIDER, "later step, the own login limited", mode);
    limited.status = 529;
    every_failure_of_step(&after, FOREBAY_STEP_CALL_PROVIDER, "later step, the own service overloaded", mode);
    limited.status = 401;
    own.refused_at = own.now;
    every_failure_of_step(&after, FOREBAY_STEP_CALL_PROVIDER, "later step, the own login refused again", mode);
    own.refused_at = 0;
    every_failure_of_step(&after, FOREBAY_STEP_ANSWER_OWN_SERVICE, "later step, the own login refused", mode);
    limited.status = 529;
    after.provider_count = 0;
    every_failure_of_step(&after, FOREBAY_STEP_ANSWER_OWN_SERVICE, "later step, nobody after the own login", mode);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
    own.has_rest_until = 1;
    own.rest_until = 9000;
    every_failure_of_step(&asked, FOREBAY_STEP_CALL_PROVIDER, "first step, the own login resting", mode);
    asked.operation = FOREBAY_OPERATION_OTHER_PROMPT;
    every_failure_of_step(&asked, FOREBAY_STEP_PASS_THROUGH, "first step, a batch for the own login", mode);
    asked.operation = FOREBAY_OPERATION_ANSWERED_HERE;
    own.has_body = 0;
    every_failure_of_step(&asked, FOREBAY_STEP_PASS_THROUGH, "first step, a lookup for the own login", mode);
    asked.operation = FOREBAY_OPERATION_MESSAGE;
    asked.slots = own_only_slots;
    own.header_count = 0;
    every_failure_of_step(&asked, FOREBAY_STEP_REPLY, "first step, no login for the own login", mode);
}

/** A file saying that beta, the plugin beta-login, served alpha-large last. */
static char *served_by_beta(void) {
    char *folder = support_scratch();
    char *file = support_join(folder, "served.json");
    support_write(file, "{\"format\":1,\"served\":{\"alpha-large\":{\"provider\":\"beta\",\"plugin\":\"beta-login\",\"at\":0}}}");
    free(folder);
    return file;
}

/** A model whose provider is not running, or not told of, while another offers it. */
static void every_failure_of_a_hold(allocation_failure_mode mode) {
    static const forebay_planned_provider stopped[] = {{"beta-login", 0, 0, 0, 0, 0, "it stopped"}};
    static const forebay_planned_provider serving[] = {{"beta", 1, 0, 0, 0, 0, "it runs"}};
    static const char *const alpha_alone[] = {"alpha"};
    char *file = served_by_beta();
    forebay_session_plan plan = SPISOR_INIT(forebay_session_plan);
    forebay_step_argument held = first_step();
    held.slot_count = 0;
    held.model = "alpha-large";
    held.providers = alpha_alone;
    held.provider_count = 1;
    held.servers = servers_from(file);
    free(file);
    held.session = &plan;
    plan.providers = stopped;
    plan.provider_count = 1;
    every_failure_of_step(&held, FOREBAY_STEP_REPLY, "first step, who served the model is down", mode);
    plan.providers = serving;
    every_failure_of_step(&held, FOREBAY_STEP_REPLY, "first step, who served the model is not there yet", mode);
    plan.provider_count = 0;
    plan.unknown = "its file is cut short";
    every_failure_of_step(&held, FOREBAY_STEP_REPLY, "first step, it cannot be told who runs", mode);
    routing_definition()->release_servers(NULL, held.servers);
}

/** A model two providers offer, which goes to the one that served it last. */
static void every_failure_of_the_one_of_two(allocation_failure_mode mode) {
    static const forebay_catalog_model twice_offered = {"alpha-large", "Alpha Large", 0, 0, 0, 0, 0, NULL, 0};
    static const forebay_catalog_provider both[] = {{"alpha", &twice_offered, 1, 0, NULL, 0, NULL}, {"beta", &twice_offered, 1, 0, NULL, 0, NULL}};
    char *file = served_by_beta();
    forebay_step_argument asked = first_step();
    asked.slot_count = 0;
    asked.model = "alpha-large";
    asked.catalog = both;
    asked.catalog_count = 2;
    asked.servers = servers_from(file);
    free(file);
    every_failure_of_step(&asked, FOREBAY_STEP_CALL_PROVIDER, "first step, two offer the model and one served it", mode);
    routing_definition()->release_servers(NULL, asked.servers);
    asked.servers = NULL;
    if (routing_definition()->servers_open(NULL, &asked.servers, NULL) != SPISOR_OK) {
        support_fail("a record that was not read", "it was refused");
    }
    every_failure_of_step(&asked, FOREBAY_STEP_READ_SERVERS, "first step, two offer the model and the record was not read", mode);
    routing_definition()->release_servers(NULL, asked.servers);
}

/** Has the record know what the step learns, so that no later one makes it grow. */
static void learn_once(const forebay_step_argument *argument) {
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    if (routing_definition()->step(NULL, argument, &answer, NULL) != SPISOR_OK || answer.learned == NULL) {
        support_fail("a change", "the step learned nothing");
    }
    routing_definition()->release_walk(NULL, answer.walk);
    routing_definition()->release_step_answer(NULL, &answer);
}

/** A model another provider served before, asked for and answered, which tells of the change. */
static void every_failure_of_a_change(allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_step_argument moved = first_step();
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    moved.slot_count = 0;
    moved.model = "alpha-large";
    char *file = served_by_beta();
    moved.servers = servers_from(file);
    free(file);
    every_failure_of_step(&moved, FOREBAY_STEP_CALL_PROVIDER, "first step, a model another provider served", mode);
    if (routing->step(NULL, &moved, &answer, NULL) != SPISOR_OK || answer.walk == NULL) {
        support_fail("a change", "the first step answered no walk");
        return;
    }
    forebay_report report = report_of(FOREBAY_REPORT_RESPONSE, NULL);
    forebay_step_argument answered = later_step(answer.walk, &report);
    report.plugin = "alpha-login";
    answered.servers = moved.servers;
    learn_once(&answered);
    every_failure_of_step(&answered, FOREBAY_STEP_DONE, "later step, a model another provider served", mode);
    routing->release_servers(NULL, moved.servers);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
}

/** A report read over another map than the walk began with, and the walk gone on with once the models were asked for anew. */
static void every_failure_after_the_map_changed(const forebay_walk *walk, allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_report failed = report_of(FOREBAY_REPORT_FAILURE, NULL);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    forebay_step_argument later = later_step(walk, &failed);
    failed.status = 504;
    later.slots = own_only_slots;
    every_failure_of_step(&later, FOREBAY_STEP_REPLY, "later step, the map changed", mode);
    failed.status = 410;
    if (routing->step(NULL, &later, &answer, NULL) != SPISOR_OK || answer.kind != FOREBAY_STEP_REFRESH_MODELS || answer.walk == NULL) {
        support_fail("a model that went", "the step answered no walk to go on with");
        return;
    }
    forebay_step_argument resumed = first_step();
    resumed.walk = answer.walk;
    resumed.refreshed = 1;
    every_failure_of_step(&resumed, FOREBAY_STEP_CALL_PROVIDER, "a walk gone on with, another target", mode);
    resumed.slots = own_only_slots;
    every_failure_of_step(&resumed, FOREBAY_STEP_REPLY, "a walk gone on with, nobody left", mode);
    resumed.slots = slots;
    resumed.catalog = others;
    every_failure_of_step(&resumed, FOREBAY_STEP_REPLY, "a walk gone on with, every target gone", mode);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
}

static void every_failure_of_the_steps(allocation_failure_mode mode) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_step_argument first = first_step();
    forebay_step_argument unnamed = first_step();
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    unnamed.model = NULL;
    every_failure_of_step(&first, FOREBAY_STEP_CALL_PROVIDER, "first step", mode);
    every_failure_of_the_one_of_two(mode);
    every_failure_of_a_change(mode);
    every_failure_of_a_hold(mode);
    every_failure_of_the_own_login(mode);
    every_failure_of_step(&unnamed, FOREBAY_STEP_REFRESH_MODELS, "first step naming no model", mode);
    every_failure_of_the_steps_of_the_gone(mode);
    every_failure_of_the_unrouted_steps(mode);
    if (routing->step(NULL, &first, &answer, &refusal) != SPISOR_OK || answer.walk == NULL) {
        support_fail("later step", "the first step answered no walk");
        return;
    }
    every_failure_of_a_report(answer.walk, FOREBAY_REPORT_THROWN, "boom", FOREBAY_STEP_CALL_PROVIDER, "later step",
                              mode);
    every_failure_of_a_report(answer.walk, FOREBAY_REPORT_THROWN, NULL, FOREBAY_STEP_CALL_PROVIDER,
                              "later step, a throw with no message", mode);
    every_failure_of_a_report(answer.walk, FOREBAY_REPORT_STREAM_FAILED, NULL, FOREBAY_STEP_END_STREAM,
                              "later step, a failed stream with no message", mode);
    every_failure_of_a_waiting_failure(answer.walk, mode);
    every_failure_of_the_next_account(answer.walk, mode);
    every_failure_of_the_noticed_steps(answer.walk, mode);
    every_failure_after_the_map_changed(answer.walk, mode);
    routing->release_walk(NULL, answer.walk);
    routing->release_step_answer(NULL, &answer);
}

static uint32_t notice_due_at(forebay_notices *notices, const char *model, double now, spisor_status *status) {
    const forebay_routing_definition *routing = routing_definition();
    forebay_notice_due_argument argument = SPISOR_INIT(forebay_notice_due_argument);
    forebay_notice_due_answer answer = SPISOR_INIT(forebay_notice_due_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.notices = notices;
    argument.kind = FOREBAY_NOTICE_FALLBACK;
    argument.model = model;
    argument.now = now;
    *status = routing->notice_due(NULL, &argument, &answer, &refusal);
    routing->release_refusal(NULL, &refusal);
    return answer.due;
}

/** A ledger holding `count` models, `model-0` the earliest, each shown at 1000 or later. */
static forebay_notices *ledger_holding(int count) {
    forebay_notices *notices = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = SPISOR_OK;
    char model[32];
    if (routing_definition()->notices_open(NULL, &notices, &refusal) != SPISOR_OK) {
        support_fail("notice ledger", "the ledger did not open");
    }
    for (int number = 0; number < count; number++) {
        snprintf(model, sizeof model, "model-%d", number);
        notice_due_at(notices, model, 1000 + number, &status);
    }
    return notices;
}

/** Whether the ledger answers as one that recorded `fresh` exactly when it was due, and lost no model it held. */
static int ledger_answers_as_left(forebay_notices *notices, spisor_status failed_status, uint32_t failed_due) {
    spisor_status status = SPISOR_OK;
    uint32_t held_due = notice_due_at(notices, "model-0", 2000, &status);
    uint32_t fresh_due = notice_due_at(notices, "fresh", 2000, &status);
    if (failed_status == SPISOR_OUT_OF_MEMORY) {
        return failed_due == 0 && fresh_due == 1 && held_due == 0;
    }
    return failed_status == SPISOR_OK && failed_due == 1 && fresh_due == 0;
}

/** One failing ask of a model the ledger of `held` models never recorded: 1 to go on, 0 once it ran whole or failed. */
static int fail_notice_due_once(int held, const char *label, allocation_failure_mode mode, uint64_t attempt) {
    int64_t baseline = spisor_memory_live_blocks();
    forebay_notices *notices = ledger_holding(held);
    spisor_status status = SPISOR_OK;
    fail_allocation(mode, attempt);
    uint32_t due = notice_due_at(notices, "fresh", 2000, &status);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int answered = ledger_answers_as_left(notices, status, due);
    routing_definition()->release_notices(NULL, notices);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu answered %d, due %u, %s, leaving %lld blocks",
                      (unsigned long long)attempt, (int)status, (unsigned)due, answered ? "as required" : "wrongly",
                      (long long)leaked);
        return 0;
    }
    return failed;
}

static int fail_notices_open_once(const char *label, allocation_failure_mode mode, uint64_t attempt) {
    forebay_notices *notices = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = routing_definition()->notices_open(NULL, &notices, &refusal);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int answered = status == SPISOR_OUT_OF_MEMORY ? notices == NULL : status == SPISOR_OK && notices != NULL;
    routing_definition()->release_notices(NULL, notices);
    routing_definition()->release_refusal(NULL, &refusal);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !answered) {
        support_failf(label, "failing allocation %llu answered %d, leaving %lld blocks", (unsigned long long)attempt,
                      (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

/** Fails every allocation of an open, and of a new model's ask of a ledger with room and of a full one. */
static void every_failure_of_the_notice_ledger(allocation_failure_mode mode) {
    char label[80];
    uint64_t attempt = 1;
    snprintf(label, sizeof label, "notices_open%s", allocation_failure_mode_name(mode));
    while (attempt < 1000 && fail_notices_open_once(label, mode, attempt)) {
        attempt++;
    }
    static const int held_counts[] = {1, 256};
    for (size_t index = 0; index < sizeof held_counts / sizeof held_counts[0]; index++) {
        snprintf(label, sizeof label, "notice_due of a ledger holding %d%s", held_counts[index],
                 allocation_failure_mode_name(mode));
        for (attempt = 1; attempt < 1000 && fail_notice_due_once(held_counts[index], label, mode, attempt);) {
            attempt++;
        }
    }
}

int main(void) {
    spisor_json_use_library_allocator();
    char *list = support_read_text(ROUTING_VECTOR_LIST);
    int count = 0;
    if (list == NULL) {
        support_fail("vector list", ROUTING_VECTOR_LIST);
        return 1;
    }
    for (char *line = strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        if (line[0] != '\0') {
            every_failure_of_vector(line, FAIL_ONE_ALLOCATION);
            every_failure_of_vector(line, FAIL_EVERY_LATER_ALLOCATION);
            every_failure_of_catalog(line, FAIL_ONE_ALLOCATION);
            every_failure_of_catalog(line, FAIL_EVERY_LATER_ALLOCATION);
            count++;
        }
    }
    free(list);
    every_failure_of_the_steps(FAIL_ONE_ALLOCATION);
    every_failure_of_the_steps(FAIL_EVERY_LATER_ALLOCATION);
    every_failure_of_the_notice_ledger(FAIL_ONE_ALLOCATION);
    every_failure_of_the_notice_ledger(FAIL_EVERY_LATER_ALLOCATION);
    a_refused_timer_reported_again_does_what_it_would_have();
    printf("routing_out_of_memory_test: %d vectors and the steps, every allocation failed singly and for good\n",
           count);
    return support_summary("routing_out_of_memory_test");
}

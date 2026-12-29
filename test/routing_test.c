#include "support.h"

#include "spisor/json_allocation.h"
#include "routing_call.h"
#include "spisor/allocation.h"

/**
 * @file
 * Every routing vector called through the definition, its answer compared with the result the vector writes; a vector
 * with `"status": 1` is a call the definition refuses as MALFORMED. Then the calls no vector writes: structs absent,
 * short or not empty, a required text NULL, an array NULL beside a count, and enum values the header does not name.
 */

static void expect_answer(const cJSON *vector, const routing_call *call, const routing_answers *answers,
                          const char *path) {
    const cJSON *result = cJSON_GetObjectItemCaseSensitive(vector, "result");
    if (cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(vector, "status"))) {
        if (answers->status != SPISOR_MALFORMED || answers->refusal.detail == NULL || answers->refusal.fix == NULL) {
            support_failf(path, "expected MALFORMED with a refusal, got %d", (int)answers->status);
        }
        return;
    }
    cJSON *actual = routing_result_of(call, answers);
    if (!cJSON_Compare(actual, result, 1)) {
        char *wanted = cJSON_PrintUnformatted(result);
        char *got = cJSON_PrintUnformatted(actual);
        support_failf(path, "status %d\n  expected %s\n  actual   %s", (int)answers->status, wanted, got);
        cJSON_free(wanted);
        cJSON_free(got);
    }
    cJSON_Delete(actual);
}

static void run_vector(const char *path) {
    cJSON *vector = spisor_vector_read(path);
    cJSON *argument = cJSON_GetObjectItemCaseSensitive(vector, "argument");
    routing_call call;
    routing_answers answers;
    if (vector == NULL || cJSON_GetObjectItemCaseSensitive(vector, "result") == NULL ||
        !routing_read_call(routing_text_of(vector, "function"), argument, &call)) {
        support_fail(path, "not a vector the definition's structs can hold");
    } else {
        routing_make_call(&call, &answers);
        expect_answer(vector, &call, &answers, path);
        routing_release_answers(&answers);
        routing_release_call(&call);
    }
    routing_blocks_release();
    cJSON_Delete(vector);
}

static int run_every_vector(void) {
    char *list = support_read_text(ROUTING_VECTOR_LIST);
    if (list == NULL) {
        support_fail("vector list", ROUTING_VECTOR_LIST);
        return 0;
    }
    int count = 0;
    for (char *line = strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        if (line[0] != '\0') {
            run_vector(line);
            count++;
        }
    }
    free(list);
    return count;
}

static void expect_malformed(spisor_status status, spisor_refusal *refusal, const char *label) {
    if (status != SPISOR_MALFORMED || refusal->detail == NULL || refusal->fix == NULL) {
        support_failf(label, "expected MALFORMED with a refusal, got %d", (int)status);
    }
    if (refusal->fix != NULL && (strstr(refusal->fix, "JSON") != NULL || strstr(refusal->fix, "send ") != NULL)) {
        support_failf(label, "the fix speaks JSON, not the struct: %s", refusal->fix);
    }
    routing_definition()->release_refusal(NULL, refusal);
}

static const forebay_routing_profile tier_profile = {
    sizeof(forebay_routing_profile), "p", NULL, 0, NULL, 0, "(opus)", NULL, NULL, 0, 0};

static void refuses_malformed_tiers(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_tiers_argument argument = SPISOR_INIT(forebay_tiers_argument);
    forebay_tiers_answer answer = SPISOR_INIT(forebay_tiers_answer);
    forebay_routing_profile no_source = tier_profile;
    expect_malformed(routing->tiers(NULL, NULL, &answer, &refusal), &refusal, "tiers without an argument");
    expect_malformed(routing->tiers(NULL, &argument, &answer, &refusal), &refusal, "tiers without a profile");
    no_source.tier_source_provider = NULL;
    argument.profile = &no_source;
    expect_malformed(routing->tiers(NULL, &argument, &answer, &refusal), &refusal,
                     "tiers without tier_source_provider");
    argument.profile = &tier_profile;
    argument.provider_count = 2;
    expect_malformed(routing->tiers(NULL, &argument, &answer, &refusal), &refusal, "tiers, a count at no catalog");
    argument.provider_count = 0;
    answer.count = 3;
    expect_malformed(routing->tiers(NULL, &argument, &answer, &refusal), &refusal,
                     "tiers into an answer whose count is not zero beside no storage");
    answer.count = 0;
    argument.size = 4;
    expect_malformed(routing->tiers(NULL, &argument, &answer, &refusal), &refusal, "tiers, a short argument");
}

static void refuses_malformed_failures_and_ports(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_failure_argument failure = SPISOR_INIT(forebay_failure_argument);
    forebay_failure_answer failed = SPISOR_INIT(forebay_failure_answer);
    forebay_port_argument port = SPISOR_INIT(forebay_port_argument);
    forebay_port_answer ported = SPISOR_INIT(forebay_port_answer);
    failure.reason = 9;
    failure.detail = "gone";
    expect_malformed(routing->failure(NULL, &failure, &failed, &refusal), &refusal, "failure of an unknown reason");
    failure.reason = FOREBAY_UPSTREAM_UNREACHABLE;
    expect_malformed(routing->failure(NULL, &failure, &failed, &refusal), &refusal, "unreachable without upstream");
    port.interface_command = "host-cli ui";
    expect_malformed(routing->port(NULL, &port, &ported, &refusal), &refusal, "port without a value");
}

static void refuses_a_request_to_pass_through_without_its_method(void) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_pass_through_argument pass = SPISOR_INIT(forebay_pass_through_argument);
    forebay_pass_through_answer passed = SPISOR_INIT(forebay_pass_through_answer);
    pass.upstream = "https://api.example.test";
    pass.url = "/v1/files";
    pass.placeholder_authorization = "Bearer placeholder";
    expect_malformed(routing_definition()->pass_through(NULL, &pass, &passed, &refusal), &refusal,
                     "a request to pass through without its method");
}

static void every_repeat_of_a_reply_header_is_kept(void) {
    static const forebay_pair headers[] = {{"set-cookie", "a=1"}, {"connection", "x-one"}, {"x-one", "1"},
                                           {"x-two", "2"},        {"connection", "x-two"}, {"set-cookie", "b=2"}};
    static const char *const kept[] = {"a=1", "b=2"};
    forebay_reply_headers_argument argument = SPISOR_INIT(forebay_reply_headers_argument);
    forebay_reply_headers_answer answer = SPISOR_INIT(forebay_reply_headers_answer);
    argument.headers = headers;
    argument.header_count = sizeof headers / sizeof headers[0];
    if (routing_definition()->reply_headers(NULL, &argument, &answer, NULL) != SPISOR_OK ||
        answer.header_count != 2) {
        support_failf("reply headers", "expected both cookies and nothing else, got %d headers", (int)answer.header_count);
    }
    for (size_t at = 0; at < answer.header_count && at < 2; at++) {
        if (strcmp(answer.headers[at].name, "set-cookie") != 0 || strcmp(answer.headers[at].value, kept[at]) != 0) {
            support_failf("reply headers", "header %d is %s: %s", (int)at, answer.headers[at].name,
                          answer.headers[at].value);
        }
    }
    routing_definition()->release_reply_headers_answer(NULL, &answer);
}

static void refuses_malformed_steps(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_step_argument step = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer stepped = SPISOR_INIT(forebay_step_answer);
    forebay_arrival_argument arrival = SPISOR_INIT(forebay_arrival_argument);
    forebay_arrival_answer arrived = SPISOR_INIT(forebay_arrival_answer);
    forebay_pair unnamed = {NULL, "x"};
    step.profile = &tier_profile;
    expect_malformed(routing->step(NULL, &step, &stepped, &refusal), &refusal, "a first step without interface_command");
    step.interface_command = "forebay";
    step.provider_count = 1;
    expect_malformed(routing->step(NULL, &step, &stepped, &refusal), &refusal, "a step, a count at no providers");
    arrival.path = "/";
    arrival.headers = &unnamed;
    arrival.header_count = 1;
    arrival.port = 80;
    expect_malformed(routing->arrival(NULL, &arrival, &arrived, &refusal), &refusal, "an arrival, an unnamed header");
}

static void refuses_malformed_model_entries(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_model_entries_argument argument = SPISOR_INIT(forebay_model_entries_argument);
    forebay_model_entries_answer answer = SPISOR_INIT(forebay_model_entries_answer);
    const forebay_catalog_model unnamed = {.name = "x"};
    const forebay_catalog_provider provider = {"p", &unnamed, 1, 0, NULL, 0, NULL};
    expect_malformed(routing->model_entries(NULL, NULL, &answer, &refusal), &refusal, "entries without an argument");
    expect_malformed(routing->model_entries(NULL, &argument, &answer, &refusal), &refusal,
                     "entries without a profile");
    argument.profile = &tier_profile;
    argument.catalog_count = 1;
    expect_malformed(routing->model_entries(NULL, &argument, &answer, &refusal), &refusal,
                     "entries, a count at no catalog");
    argument.catalog = &provider;
    expect_malformed(routing->model_entries(NULL, &argument, &answer, &refusal), &refusal,
                     "entries, a model without an id");
    argument.catalog_count = 0;
    answer.entry_count = 2;
    expect_malformed(routing->model_entries(NULL, &argument, &answer, &refusal), &refusal,
                     "entries into an answer whose count is not zero beside no storage");
    answer.entry_count = 0;
    argument.size = 4;
    expect_malformed(routing->model_entries(NULL, &argument, &answer, &refusal), &refusal,
                     "entries, a short argument");
}

static void refuses_malformed_catalog_calls(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_catalog_open_argument open = SPISOR_INIT(forebay_catalog_open_argument);
    forebay_catalog_open_answer opened = SPISOR_INIT(forebay_catalog_open_answer);
    forebay_catalog_event_argument event = SPISOR_INIT(forebay_catalog_event_argument);
    forebay_catalog_event_answer answer = SPISOR_INIT(forebay_catalog_event_answer);
    forebay_catalog_read_argument read = SPISOR_INIT(forebay_catalog_read_argument);
    forebay_catalog_read_answer snapshot = SPISOR_INIT(forebay_catalog_read_answer);
    spisor_value settings = {.kind = SPISOR_VALUE_RECORD};
    spisor_value number = {.kind = SPISOR_VALUE_NUMBER};
    expect_malformed(routing->catalog_open(NULL, NULL, &opened, &refusal), &refusal, "a catalog opened from nothing");
    expect_malformed(routing->catalog_open(NULL, &open, &opened, &refusal), &refusal, "a catalog without a profile");
    open.profile = &tier_profile;
    expect_malformed(routing->catalog_open(NULL, &open, &opened, &refusal), &refusal, "a catalog without settings");
    open.settings = &number;
    expect_malformed(routing->catalog_open(NULL, &open, &opened, &refusal), &refusal,
                     "a catalog whose settings are no record");
    open.settings = &settings;
    open.now = NAN;
    expect_malformed(routing->catalog_open(NULL, &open, &opened, &refusal), &refusal, "a catalog at no finite now");
    event.kind = FOREBAY_CATALOG_READ;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "an event of no catalog");
    expect_malformed(routing->catalog_read(NULL, &read, &snapshot, &refusal), &refusal, "a read of no catalog");
    expect_malformed(routing->catalog_event(NULL, NULL, &answer, &refusal), &refusal, "an event of nothing");
    routing->release_catalog(NULL, NULL);
    routing->release_catalog_open_answer(NULL, NULL);
    routing->release_catalog_event_answer(NULL, NULL);
    routing->release_catalog_read_answer(NULL, NULL);
}

/** Opens a catalog over `tier_profile` at 0, or fails the test and answers NULL. */
static forebay_catalog *opened_catalog(const char *label) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_catalog_open_argument open = SPISOR_INIT(forebay_catalog_open_argument);
    forebay_catalog_open_answer opened = SPISOR_INIT(forebay_catalog_open_answer);
    spisor_value settings = {.kind = SPISOR_VALUE_RECORD};
    open.profile = &tier_profile;
    open.settings = &settings;
    if (routing->catalog_open(NULL, &open, &opened, &refusal) != SPISOR_OK) {
        support_fail(label, "the catalog did not open");
    }
    forebay_catalog *catalog = opened.catalog;
    routing->release_catalog_open_answer(NULL, &opened);
    return catalog;
}

/** A full id is the provider's name, a colon and its model, so a name holding either sign would read as another's. */
static void refuses_a_provider_whose_name_would_not_stand_in_an_id(void) {
    const forebay_routing_definition *routing = routing_definition();
    static const char *const NAMES[] = {"al:pha", "al/pha"};
    static const char *const OFFERED[] = {"layer"};
    for (size_t index = 0; index < sizeof NAMES / sizeof *NAMES; index++) {
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
        forebay_catalog_event_argument event = SPISOR_INIT(forebay_catalog_event_argument);
        forebay_catalog_event_answer answer = SPISOR_INIT(forebay_catalog_event_answer);
        const forebay_catalog_provider named = {.provider = NAMES[index]};
        event.catalog = opened_catalog(NAMES[index]);
        event.kind = FOREBAY_CATALOG_READ;
        event.implementations = OFFERED;
        event.implementation_count = 1;
        if (routing->catalog_event(NULL, &event, &answer, &refusal) != SPISOR_OK) {
            support_fail(NAMES[index], "the round did not open");
        }
        routing->release_catalog_event_answer(NULL, &answer);
        event.kind = FOREBAY_CATALOG_ANSWERED;
        event.round = 1;
        event.implementation = OFFERED[0];
        event.models = &named;
        spisor_status status = routing->catalog_event(NULL, &event, &answer, &refusal);
        if (refusal.detail == NULL || strstr(refusal.detail, "name") == NULL) {
            support_fail(NAMES[index], "the refusal does not speak of the name");
        }
        expect_malformed(status, &refusal, NAMES[index]);
        routing->release_catalog(NULL, event.catalog);
    }
}

static void refuses_malformed_catalog_events(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_catalog_event_argument event = SPISOR_INIT(forebay_catalog_event_argument);
    forebay_catalog_event_answer answer = SPISOR_INIT(forebay_catalog_event_answer);
    const char *const unnamed[] = {"a", NULL};
    event.catalog = opened_catalog("malformed catalog events");
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "an event of no kind");
    event.kind = FOREBAY_CATALOG_MODEL_GONE + 1;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "an event of an unnamed kind");
    event.kind = FOREBAY_CATALOG_READ;
    event.now = INFINITY;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "an event at no finite now");
    event.now = 0;
    event.implementation_count = 1;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "a count at no list");
    event.implementations = unnamed;
    event.implementation_count = 2;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "a list holding a NULL");
    event.implementation_count = 0;
    event.kind = FOREBAY_CATALOG_TIMER;
    event.timer = FOREBAY_CATALOG_PERIOD + 1;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "a timer of an unnamed kind");
    event.kind = FOREBAY_CATALOG_READ;
    answer.log_count = 1;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal,
                     "an event into an answer whose count is not zero beside no storage");
    answer.log_count = 0;
    event.size = 4;
    expect_malformed(routing->catalog_event(NULL, &event, &answer, &refusal), &refusal, "an event, a short argument");
    routing->release_catalog(NULL, event.catalog);
}

/** A caller compiled before the defaults were appended has a profile ending at `unserved_model_pattern`. */
static void a_profile_short_of_its_defaults_fills_no_default(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_routing_profile short_profile = tier_profile;
    const forebay_catalog_model models[] = {{"own", "Own", 1, 5, 0, 0, 0, NULL, 0}, {"none", NULL, 0, 0, 0, 0, 0, NULL, 0}};
    const forebay_catalog_provider provider = {"p", models, 2, 0, NULL, 0, NULL};
    forebay_model_entries_argument argument = SPISOR_INIT(forebay_model_entries_argument);
    forebay_model_entries_answer answer = SPISOR_INIT(forebay_model_entries_answer);
    short_profile.size = (uint32_t)(offsetof(forebay_routing_profile, unserved_model_pattern) + sizeof(const char *));
    short_profile.default_context = 7;
    short_profile.default_output = 8;
    argument.profile = &short_profile;
    argument.catalog = &provider;
    argument.catalog_count = 1;
    spisor_status status = routing->model_entries(NULL, &argument, &answer, &refusal);
    if (status != SPISOR_OK || answer.entry_count != 2 || answer.entries[0].has_context != 1 ||
        answer.entries[0].context != 5 || answer.entries[0].has_output != 0 || answer.entries[1].has_context != 0 ||
        answer.entries[1].has_output != 0 || strcmp(answer.entries[1].name, "none") != 0) {
        support_failf("a profile short of its defaults", "answered %d with %zu entries", (int)status,
                      answer.entry_count);
    }
    routing->release_model_entries_answer(NULL, &answer);
    routing->release_refusal(NULL, &refusal);
    if (answer.entries != NULL || answer.entry_count != 0 || answer.storage != NULL) {
        support_fail("a released entries answer", "is not empty");
    }
}

/** A caller compiled before the reply kind was appended has a limits answer ending at `refresh_every_milliseconds`. */
static void a_limits_answer_short_of_the_reply_kind_gets_every_limit_but_it(void) {
    const forebay_routing_definition *routing = routing_definition();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_limits_answer answer = SPISOR_INIT(forebay_limits_answer);
    answer.size = (uint32_t)(offsetof(forebay_limits_answer, refresh_every_milliseconds) + sizeof(uint64_t));
    answer.too_large_reply_kind = 99;
    spisor_status status = routing->limits(NULL, &answer, &refusal);
    if (status != SPISOR_OK || answer.too_large_status != 413 || answer.too_large_reply_kind != 99) {
        support_failf("a limits answer short of the reply kind", "answered %d, kind %u", (int)status,
                      (unsigned)answer.too_large_reply_kind);
    }
    routing->release_refusal(NULL, &refusal);
}

int main(void) {
    spisor_json_use_library_allocator();
    int vectors = run_every_vector();
    if (vectors == 0) {
        support_fail("vectors", "no routing vector was found");
    }
    refuses_malformed_tiers();
    refuses_malformed_failures_and_ports();
    refuses_a_request_to_pass_through_without_its_method();
    every_repeat_of_a_reply_header_is_kept();
    refuses_malformed_steps();
    refuses_malformed_model_entries();
    refuses_malformed_catalog_calls();
    refuses_malformed_catalog_events();
    refuses_a_provider_whose_name_would_not_stand_in_an_id();
    a_profile_short_of_its_defaults_fills_no_default();
    a_limits_answer_short_of_the_reply_kind_gets_every_limit_but_it();
    printf("routing_test: %d vectors\n", vectors);
    return support_summary("routing_test");
}

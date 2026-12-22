#include "support.h"

#include "spisor/definition.h"
#include "spisor/json_allocation.h"
#include "routing_blocks.h"

/**
 * @file
 * routing's step through its definition, one scenario per function: each call's structs are read from the JSON a
 * scenario writes, and each answer written back as the step and log JSON it expects, so a scenario reads as the
 * walk it describes. A walk is the library's handle, handed back as it came. A scenario's profile naming no
 * `defaultOutput` is handed in short of the defaults, so it declares none.
 */

#define REQUESTED "acme-large-1"
#define LOGIN_COMMAND "host-cli action session"
#define SETTINGS_FILE "/home/settings.json"
#define TWO_ENTRIES                                                                                        \
    "{\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false}," \
    "{\"provider\":\"beta\",\"model\":\"beta-large\",\"name\":\"Beta Large\",\"derived\":false}]}"
#define BOTH_RUNNING "[\"alpha\",\"beta\"]"
#define NO_CATALOG "{}"
#define DERIVED_DEFAULT \
    "{\"default\":[{\"provider\":\"alpha\",\"model\":\"alpha-small\",\"name\":\"Alpha Small\",\"derived\":true}]}"
#define FALLBACK_NOTICE                                                                                          \
    "[{\"kind\":\"fallback\",\"model\":\"" REQUESTED "\",\"text\":\"alpha's alpha-large could not serve " \
    REQUESTED ", so beta's beta-large answered in its place.\"}]"
#define RATE_LIMITED_NOTICE                                                                                      \
    "[{\"kind\":\"rate_limited\",\"model\":\"" REQUESTED "\",\"text\":\"A rate limit stopped " REQUESTED   \
    " and no other model could serve it, so the request is refused until the limit resets.\"}]"
#define DEFAULT_ENTRY \
    "{\"default\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false}]}"

/** A map whose only slot holds `model` as one the provider gamma listed before it left, with `rest` after it. */
#define GAMMA_LEFT_WITH(model, rest)                                                                             \
    "{\"$routing.gone\":[{\"provider\":\"gamma\",\"model\":\"" model "\",\"derived\":false}]" \
    rest "}"
#define GAMMA_LEFT(model) GAMMA_LEFT_WITH(model, "")
/** The refusal of a model no running provider serves. */
#define NOT_RUNNING(why)                                                                                         \
    "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"" why                      \
    ", or set routing.modelMap in " SETTINGS_FILE "\"}}"

/**
 * What one step answered: the step, the log and the notices as JSON, the walk handle, and the status with its
 * refusal.
 */
typedef struct step_result {
    spisor_status status;
    spisor_refusal refusal;
    cJSON *step;
    cJSON *log;
    cJSON *notices;
    forebay_walk *walk;
} step_result;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static void release_walk(forebay_walk *walk) {
    routing()->release_walk(NULL, walk);
}

static cJSON *parsed(const char *text) {
    cJSON *json = cJSON_Parse(text);
    if (json == NULL) {
        support_fail("scenario", text);
    }
    return json;
}

static cJSON *reply_json(const forebay_step_answer *answer) {
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddStringToObject(reply, "kind", routing_reply_kind_name(answer->reply_kind));
    if (answer->reply_kind != FOREBAY_REPLY_RATE_LIMITED) {
        cJSON_AddNumberToObject(reply, "status", answer->status);
    }
    if (answer->reply_kind == FOREBAY_REPLY_PROXY_ERROR || answer->reply_kind == FOREBAY_REPLY_API_ERROR) {
        cJSON_AddStringToObject(reply, "message", answer->message);
    } else {
        cJSON_AddItemToObject(reply, "headers", routing_pairs_json_of(answer->headers, answer->header_count));
    }
    if (answer->has_reset_at) {
        cJSON_AddNumberToObject(reply, "resetAt", answer->reset_at);
    }
    return reply;
}

static cJSON *step_json(const forebay_step_answer *answer) {
    static const char *const kinds[] = {"(none)", "passThrough", "refreshModels", "callProvider",
                                        "reply",  "endStream",   "done"};
    cJSON *step = cJSON_CreateObject();
    cJSON_AddStringToObject(step, "kind", answer->kind <= 6 ? kinds[answer->kind] : "(unknown)");
    if (answer->kind == FOREBAY_STEP_CALL_PROVIDER) {
        cJSON_AddStringToObject(step, "provider", answer->provider);
        cJSON_AddStringToObject(step, "model", answer->model);
    }
    if (answer->has_output) {
        cJSON_AddNumberToObject(step, "output", (double)answer->output);
    } else if (answer->kind == FOREBAY_STEP_REPLY) {
        cJSON_AddItemToObject(step, "reply", reply_json(answer));
    } else if (answer->kind == FOREBAY_STEP_END_STREAM) {
        cJSON *event = cJSON_CreateObject();
        cJSON_AddStringToObject(event, "event", "error");
        cJSON_AddStringToObject(event, "errorType", answer->error_type);
        cJSON_AddStringToObject(event, "message", answer->message);
        cJSON_AddItemToObject(step, "event", event);
    }
    return step;
}

static cJSON *notices_json(const forebay_step_answer *answer) {
    static const char *const kinds[] = {"(none)", "model_switched", "healed", "fallback", "rate_limited"};
    cJSON *notices = cJSON_CreateArray();
    for (size_t index = 0; index < answer->notice_count; index++) {
        const forebay_notice *notice = &answer->notices[index];
        cJSON *json = cJSON_CreateObject();
        cJSON_AddStringToObject(json, "kind", notice->kind <= 4 ? kinds[notice->kind] : "(unknown)");
        cJSON_AddStringToObject(json, "model", notice->model);
        cJSON_AddStringToObject(json, "text", notice->text);
        cJSON_AddItemToArray(notices, json);
    }
    return notices;
}

static step_result step_with(const forebay_step_argument *argument) {
    step_result result = {SPISOR_OK, SPISOR_INIT(spisor_refusal), NULL, NULL, NULL, NULL};
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    result.status = routing()->step(NULL, argument, &answer, &result.refusal);
    if (result.status == SPISOR_OK) {
        result.step = step_json(&answer);
        result.log = routing_log_json_of(answer.log, answer.log_count);
        result.notices = notices_json(&answer);
        result.walk = answer.walk;
    }
    routing()->release_step_answer(NULL, &answer);
    routing_blocks_release();
    return result;
}

static const forebay_routing_profile *profile_of(const cJSON *json) {
    forebay_routing_profile *profile = routing_blocks_take(sizeof *profile);
    *profile = *routing_profile_of(json);
    if (cJSON_GetObjectItemCaseSensitive(json, "defaultOutput") == NULL) {
        profile->size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_routing_profile, unserved_model_pattern);
    }
    return profile;
}

static step_result first_step_over(const char *profile, const char *map, const char *catalog, const char *providers,
                                   const char *request, int refreshed) {
    cJSON *profile_json = parsed(profile);
    cJSON *map_json = parsed(map);
    cJSON *catalog_json = parsed(catalog);
    cJSON *providers_json = parsed(providers);
    cJSON *request_json = parsed(request);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.model = routing_text_of(request_json, "model");
    argument.pass_through = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(request_json, "passThrough")) ? 1u : 0u;
    argument.refreshed = (uint32_t)refreshed;
    argument.login_command = LOGIN_COMMAND;
    argument.settings_file = SETTINGS_FILE;
    step_result result = step_with(&argument);
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(catalog_json);
    cJSON_Delete(providers_json);
    cJSON_Delete(request_json);
    return result;
}

static step_result first_step(const char *profile, const char *map, const char *providers, const char *request,
                              int refreshed) {
    return first_step_over(profile, map, NO_CATALOG, providers, request, refreshed);
}

static step_result requested_step(const char *map, const char *providers) {
    return first_step("{}", map, providers, "{\"model\":\"" REQUESTED "\"}", 0);
}

static uint32_t report_kind_named(const char *kind) {
    static const char *const kinds[] = {"response", "streamed", "streamFailed", "thrown", "failure"};
    for (uint32_t index = 0; kind != NULL && index < 5; index++) {
        if (strcmp(kinds[index], kind) == 0) {
            return FOREBAY_REPORT_RESPONSE + index;
        }
    }
    return 99;
}

static void read_report(const cJSON *json, forebay_report *report) {
    const cJSON *retry = cJSON_GetObjectItemCaseSensitive(json, "retryAfterMilliseconds");
    report->kind = report_kind_named(routing_text_of(json, "kind"));
    report->after_bytes = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "afterBytes")) ? 1u : 0u;
    report->message = routing_text_of(json, "message");
    report->status = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(json, "status"))
                         ? (uint32_t)cJSON_GetObjectItemCaseSensitive(json, "status")->valuedouble
                         : 0;
    report->has_retry_after = cJSON_IsNumber(retry) ? 1u : 0u;
    report->retry_after_milliseconds = cJSON_IsNumber(retry) ? retry->valuedouble : 0;
    report->now = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(json, "now"))
                      ? cJSON_GetObjectItemCaseSensitive(json, "now")->valuedouble
                      : 0;
    if (!routing_pairs_of(cJSON_GetObjectItemCaseSensitive(json, "headers"), &report->headers, &report->header_count)) {
        support_fail("scenario", "a report header that is not a string");
    }
}

static step_result reported_step(const forebay_walk *walk, const char *providers, const char *report) {
    cJSON *providers_json = parsed(providers);
    cJSON *report_json = parsed(report);
    forebay_report read = SPISOR_INIT(forebay_report);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    read_report(report_json, &read);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.walk = walk;
    argument.report = &read;
    step_result result = step_with(&argument);
    cJSON_Delete(providers_json);
    cJSON_Delete(report_json);
    return result;
}

static void expect_json(const cJSON *actual, const char *expected, const char *name, const char *label) {
    cJSON *wanted = cJSON_Parse(expected);
    if (wanted == NULL || !cJSON_Compare(actual, wanted, 1)) {
        char *got = cJSON_PrintUnformatted(actual);
        support_failf(label, "%s differs\n  expected %s\n  answer   %s", name, expected, got);
        cJSON_free(got);
    }
    cJSON_Delete(wanted);
}

static void discard_result_json(step_result *result) {
    cJSON_Delete(result->step);
    cJSON_Delete(result->log);
    cJSON_Delete(result->notices);
}

/**
 * Checks the step and, unless `log` is NULL, the log and the notices, and that a walk is present exactly when
 * expected.
 */
static forebay_walk *expect_noticed_step(step_result *result, const char *step, const char *log, const char *notices,
                                         int expects_walk, const char *label) {
    if (result->status != SPISOR_OK) {
        support_failf(label, "status %d: %s", (int)result->status,
                      result->refusal.detail == NULL ? "" : result->refusal.detail);
    } else {
        expect_json(result->step, step, "step", label);
        if (log != NULL) {
            expect_json(result->log, log, "log", label);
            expect_json(result->notices, notices, "notices", label);
        }
        if ((result->walk != NULL) != expects_walk) {
            support_failf(label, "expected %s walk", expects_walk ? "a" : "no");
        }
    }
    discard_result_json(result);
    routing()->release_refusal(NULL, &result->refusal);
    return result->walk;
}

/** expect_noticed_step for a step raising no notice. */
static forebay_walk *expect_step(step_result *result, const char *step, const char *log, int expects_walk,
                                 const char *label) {
    return expect_noticed_step(result, step, log, "[]", expects_walk, label);
}

static void expect_refused(step_result *result, const char *label) {
    if (result->status != SPISOR_REFUSED || result->refusal.detail == NULL || result->refusal.fix == NULL) {
        support_failf(label, "expected a refusal, got status %d", (int)result->status);
    }
    discard_result_json(result);
    release_walk(result->walk);
    routing()->release_refusal(NULL, &result->refusal);
}

static void expect_malformed(step_result *result, const char *label) {
    if (result->status != SPISOR_MALFORMED || result->refusal.detail == NULL || result->refusal.fix == NULL) {
        support_failf(label, "expected MALFORMED, got status %d", (int)result->status);
    }
    discard_result_json(result);
    release_walk(result->walk);
    routing()->release_refusal(NULL, &result->refusal);
}

static forebay_walk *walk_calling_alpha(const char *label) {
    step_result first = requested_step(TWO_ENTRIES, BOTH_RUNNING);
    return expect_step(&first, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}", "[]",
                       1, label);
}

static void a_stream_failing_after_bytes_ends_with_an_ir_error_event(void) {
    const char *label = "a_stream_failing_after_bytes_ends_with_an_ir_error_event";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result ended = reported_step(walk, BOTH_RUNNING,
                                      "{\"kind\":\"streamFailed\",\"afterBytes\":true,\"message\":\"socket closed\"}");
    release_walk(expect_step(
        &ended,
        "{\"kind\":\"endStream\",\"event\":{\"event\":\"error\",\"errorType\":\"api_error\","
        "\"message\":\"socket closed\"}}",
        "[{\"level\":\"warn\",\"message\":\"a stream failed after its first event: socket closed\"}]", 0, label));
    release_walk(walk);
}

static void a_stream_failing_before_bytes_falls_to_the_next_entry(void) {
    const char *label = "a_stream_failing_before_bytes_falls_to_the_next_entry";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING,
                                     "{\"kind\":\"streamFailed\",\"afterBytes\":false,\"message\":\"no first event\"}");
    release_walk(expect_step(&next, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                             "[{\"level\":\"warn\",\"message\":\"the stream of alpha-large failed on its first event, "
                             "so the next chain entry serves " REQUESTED ": no first event\"}]",
                             1, label));
    release_walk(walk);
}

static void a_fallback_stream_failing_after_bytes_counts_as_served(void) {
    const char *label = "a_fallback_stream_failing_after_bytes_counts_as_served";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"refused\"}");
    forebay_walk *second =
        expect_step(&next, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                    "[{\"level\":\"warn\",\"message\":\"alpha failed alpha-large, so the next chain entry "
                    "serves " REQUESTED ": refused\"}]",
                    1, label);
    step_result ended = reported_step(second, BOTH_RUNNING,
                                         "{\"kind\":\"streamFailed\",\"afterBytes\":true,\"message\":\"cut\"}");
    release_walk(expect_noticed_step(&ended,
                                     "{\"kind\":\"endStream\",\"event\":{\"event\":\"error\","
                                     "\"errorType\":\"api_error\",\"message\":\"cut\"}}",
                                     "[{\"level\":\"warn\",\"message\":\"a stream failed after its first event: "
                                     "cut\"},{\"level\":\"warn\",\"message\":\"beta-large served " REQUESTED
                                     " in place of alpha-large\"}]",
                                     FALLBACK_NOTICE, 0, label));
    release_walk(second);
    release_walk(walk);
}

static void no_running_provider_passes_a_model_nobody_mapped_through(void) {
    const char *label = "no_running_provider_passes_a_model_nobody_mapped_through";
    static const char *const MAPS[] = {"{}", "{\"large\":[],\"default\":[]}", DERIVED_DEFAULT, GAMMA_LEFT("other-1")};
    for (size_t index = 0; index < sizeof MAPS / sizeof MAPS[0]; index++) {
        step_result answer = requested_step(MAPS[index], "[]");
        release_walk(expect_step(&answer, "{\"kind\":\"passThrough\"}", "[]", 0, label));
    }
    step_result unnamed = first_step("{}", TWO_ENTRIES, "[]", "{}", 0);
    release_walk(expect_step(&unnamed, "{\"kind\":\"passThrough\"}", "[]", 0, label));
}

/** @implNote Sent upstream, the request and its prompt would reach a vendor the user did not choose for it. */
static void a_mapped_model_whose_provider_is_gone_is_refused_naming_it(void) {
    const char *label = "a_mapped_model_whose_provider_is_gone_is_refused_naming_it";
    static const char SKIPPED_ALPHA[] = "[{\"level\":\"warn\",\"message\":\"no running plugin provides alpha, which "
                                        "routing chose to serve alpha-large\"}]";
    static const char ALPHA_ALONE[] = "{\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\","
                                      "\"name\":\"Alpha Large\",\"derived\":false}]}";
    step_result by_slot = requested_step(ALPHA_ALONE, "[]");
    release_walk(expect_step(&by_slot,
                             NOT_RUNNING("the provider alpha is not running, and no other is, so nothing serves "
                                         REQUESTED ": start it"),
                             SKIPPED_ALPHA, 0, label));
    step_result by_id = first_step("{}", ALPHA_ALONE, "[]", "{\"model\":\"alpha-large\"}", 0);
    release_walk(expect_step(&by_id,
                             NOT_RUNNING("the provider alpha is not running, and no other is, so nothing serves "
                                         "alpha-large: start it"),
                             SKIPPED_ALPHA, 0, label));
    step_result by_default = first_step("{}", DEFAULT_ENTRY, "[]", "{\"model\":\"unknown\"}", 0);
    release_walk(expect_step(&by_default,
                             NOT_RUNNING("the provider alpha is not running, and no other is, so nothing serves "
                                         "unknown: start it"),
                             "[{\"level\":\"info\",\"message\":\"routing unknown: model_switched\"},"
                             "{\"level\":\"warn\",\"message\":\"no running plugin provides alpha, which routing chose to "
                             "serve alpha-large\"}]",
                             0, label));
}

static void a_model_a_provider_listed_before_it_left_is_refused_naming_it(void) {
    const char *label = "a_model_a_provider_listed_before_it_left_is_refused_naming_it";
    static const char SKIPPED_GAMMA[] = "[{\"level\":\"warn\",\"message\":\"no running plugin provides gamma, which "
                                        "routing chose to serve " REQUESTED "\"}]";
    step_result alone = requested_step(GAMMA_LEFT(REQUESTED), "[]");
    release_walk(expect_step(&alone,
                             NOT_RUNNING("the provider gamma is not running, and no other is, so nothing serves "
                                         REQUESTED ": start it"),
                             SKIPPED_GAMMA, 0, label));
    step_result unrefreshed = requested_step(GAMMA_LEFT(REQUESTED), BOTH_RUNNING);
    release_walk(expect_step(&unrefreshed, "{\"kind\":\"refreshModels\"}",
                             "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"}]", 0, label));
    step_result refreshed = first_step("{}", GAMMA_LEFT(REQUESTED), BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_step(&refreshed,
                             NOT_RUNNING("the provider gamma is not running, so nothing serves " REQUESTED
                                         ": start it"),
                             SKIPPED_GAMMA, 0, label));
}

/** Routing's own fallback comes first: with a default that runs, a model whose provider left is switched to it. */
static void a_model_whose_provider_left_falls_to_a_default_that_runs(void) {
    step_result answer = requested_step(
        GAMMA_LEFT_WITH(REQUESTED, ",\"default\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":"
                                   "\"Alpha Large\",\"derived\":false}]"),
        BOTH_RUNNING);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}",
        "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"}]",
        "[{\"kind\":\"model_switched\",\"model\":\"" REQUESTED "\",\"text\":\"No provider offers " REQUESTED
        ", so the default model alpha-large serves it in its place.\"}]",
        1, "a_model_whose_provider_left_falls_to_a_default_that_runs"));
}

static void a_decoded_pass_through_passes_through(void) {
    step_result answer = first_step("{}", TWO_ENTRIES, BOTH_RUNNING, "{\"passThrough\":true}", 0);
    release_walk(expect_step(&answer, "{\"kind\":\"passThrough\"}", "[]", 0, "a_decoded_pass_through_passes_through"));
}

static void a_served_first_entry_is_done_without_a_notice(void) {
    const char *label = "a_served_first_entry_is_done_without_a_notice";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result response = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_step(&response, "{\"kind\":\"done\"}", "[]", 0, label));
    step_result streamed = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"streamed\"}");
    release_walk(expect_step(&streamed, "{\"kind\":\"done\"}", "[]", 0, label));
    release_walk(walk);
}

static forebay_walk *walk_after_alpha_throws(const char *label) {
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"boom\"}");
    forebay_walk *second =
        expect_step(&next, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                    "[{\"level\":\"warn\",\"message\":\"alpha failed alpha-large, so the next chain entry "
                    "serves " REQUESTED ": boom\"}]",
                    1, label);
    release_walk(walk);
    return second;
}

static void a_thrown_entry_falls_through(void) {
    release_walk(walk_after_alpha_throws("a_thrown_entry_falls_through"));
}

static void a_fallback_serving_is_logged(void) {
    const char *label = "a_fallback_serving_is_logged";
    forebay_walk *walk = walk_after_alpha_throws(label);
    step_result served = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_noticed_step(&served, "{\"kind\":\"done\"}",
                                     "[{\"level\":\"warn\",\"message\":\"beta-large served " REQUESTED
                                     " in place of alpha-large\"}]",
                                     FALLBACK_NOTICE, 0, label));
    release_walk(walk);
}

static void the_last_entry_says_no_entry_is_left(void) {
    const char *label = "the_last_entry_says_no_entry_is_left";
    forebay_walk *walk = walk_after_alpha_throws(label);
    step_result exhausted = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"bust\"}");
    release_walk(expect_step(&exhausted,
                             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"proxyError\",\"status\":502,"
                             "\"message\":\"no chain entry could serve the request: bust\"}}",
                             "[{\"level\":\"warn\",\"message\":\"beta failed beta-large, and no chain entry is left to "
                             "serve " REQUESTED ": bust\"}]",
                             0, label));
    release_walk(walk);
}

static void a_plain_failure_is_answered_with_end_to_end_headers(void) {
    const char *label = "a_plain_failure_is_answered_with_end_to_end_headers";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result failed = reported_step(walk, BOTH_RUNNING,
                                          "{\"kind\":\"failure\",\"status\":500,\"headers\":{\"content-type\":"
                                          "\"application/json\",\"Connection\":\"close\",\"Content-Length\":\"12\","
                                          "\"content-encoding\":\"gzip\",\"x-trace\":\"t\"},\"now\":1000}");
    release_walk(expect_step(&failed,
                             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":500,"
                             "\"headers\":{\"content-type\":\"application/json\",\"x-trace\":\"t\"}}}",
                             "[]", 0, label));
    release_walk(walk);
}

static void expect_failure_headers(const char *report, uint32_t status, const char *headers, const char *label) {
    char reply[512];
    forebay_walk *walk = walk_calling_alpha(label);
    step_result failed = reported_step(walk, BOTH_RUNNING, report);
    snprintf(reply, sizeof reply,
             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":%u,\"headers\":%s}}",
             (unsigned)status, headers);
    release_walk(expect_step(&failed, reply, "[]", 0, label));
    release_walk(walk);
}

static void a_failures_wait_is_answered_as_retry_after_rounded_up(void) {
    const char *label = "a_failures_wait_is_answered_as_retry_after_rounded_up";
    expect_failure_headers("{\"kind\":\"failure\",\"status\":503,\"headers\":{\"x-trace\":\"t\"},"
                           "\"retryAfterMilliseconds\":210,\"now\":1000}",
                           503, "{\"x-trace\":\"t\",\"retry-after\":\"1\"}", label);
    expect_failure_headers("{\"kind\":\"failure\",\"status\":529,\"headers\":{},"
                           "\"retryAfterMilliseconds\":1500,\"now\":1000}",
                           529, "{\"retry-after\":\"2\"}", label);
    expect_failure_headers("{\"kind\":\"failure\",\"status\":500,\"headers\":{},"
                           "\"retryAfterMilliseconds\":30000,\"now\":1000}",
                           500, "{\"retry-after\":\"30\"}", label);
}

static void a_failures_wait_replaces_the_retry_after_its_headers_hold(void) {
    expect_failure_headers("{\"kind\":\"failure\",\"status\":503,\"headers\":{\"Retry-After\":\"30\"},"
                           "\"retryAfterMilliseconds\":5000,\"now\":1000}",
                           503, "{\"retry-after\":\"5\"}",
                           "a_failures_wait_replaces_the_retry_after_its_headers_hold");
}

static void a_failure_naming_no_wait_keeps_its_headers(void) {
    const char *label = "a_failure_naming_no_wait_keeps_its_headers";
    const char *kept = "{\"retry-after\":\"Fri, 31 Dec 1999 23:59:59 GMT\"}";
    expect_failure_headers("{\"kind\":\"failure\",\"status\":503,\"headers\":"
                           "{\"retry-after\":\"Fri, 31 Dec 1999 23:59:59 GMT\"},\"now\":1000}",
                           503, kept, label);
    expect_failure_headers("{\"kind\":\"failure\",\"status\":503,\"headers\":"
                           "{\"retry-after\":\"Fri, 31 Dec 1999 23:59:59 GMT\"},"
                           "\"retryAfterMilliseconds\":0,\"now\":1000}",
                           503, kept, label);
}

static forebay_walk *walk_after_alpha_limited(const char *report, const char *label) {
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, report);
    forebay_walk *second =
        expect_step(&next, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                    "[{\"level\":\"warn\",\"message\":\"alpha-large is rate limited, so the next chain "
                    "entry serves " REQUESTED "\"}]",
                    1, label);
    release_walk(walk);
    return second;
}

static void a_rate_limited_entry_falls_through(void) {
    release_walk(walk_after_alpha_limited("{\"kind\":\"failure\",\"status\":429,\"headers\":{},\"now\":1000}",
                                          "a_rate_limited_entry_falls_through"));
}

/** Has the walk's last entry go as `report`, every entry then spent, so the request is refused as rate limited. */
static void expect_exhausted_reply(forebay_walk *walk, const char *report, const char *reply, const char *log,
                                   const char *label) {
    step_result exhausted = reported_step(walk, BOTH_RUNNING, report);
    release_walk(expect_noticed_step(&exhausted, reply, log, RATE_LIMITED_NOTICE, 0, label));
    release_walk(walk);
}

static void exhaustion_after_a_limit_answers_rate_limited(void) {
    const char *label = "exhaustion_after_a_limit_answers_rate_limited";
    forebay_walk *walk = walk_after_alpha_limited(
        "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"30\"},\"now\":1000}", label);
    expect_exhausted_reply(walk, "{\"kind\":\"thrown\",\"message\":\"bust\"}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":"
                           "\"30\"},\"resetAt\":31000}}",
                           "[{\"level\":\"warn\",\"message\":\"beta failed beta-large, and no chain entry is left to "
                           "serve " REQUESTED ": bust\"}]",
                           label);
}

static void the_latest_reset_and_the_last_headers_are_kept(void) {
    const char *label = "the_latest_reset_and_the_last_headers_are_kept";
    const char *first = "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"30\",\"x-first\":\"1\"},"
                        "\"now\":1000}";
    const char *exhausted_log = "[{\"level\":\"warn\",\"message\":\"beta-large is rate limited, and no chain entry is "
                                "left to serve " REQUESTED "\"}]";
    expect_exhausted_reply(walk_after_alpha_limited(first, label),
                           "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"x-second\":\"2\"},\"now\":2000}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"x-second\":\"2\"},"
                           "\"resetAt\":31000}}",
                           exhausted_log, label);
    expect_exhausted_reply(walk_after_alpha_limited(first, label),
                           "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"5\"},\"now\":2000}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":"
                           "\"5\"},\"resetAt\":31000}}",
                           exhausted_log, label);
}

static void milliseconds_win_over_retry_after_in_a_report(void) {
    const char *label = "milliseconds_win_over_retry_after_in_a_report";
    forebay_walk *walk =
        walk_after_alpha_limited("{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"30\"},"
                                 "\"retryAfterMilliseconds\":500,\"now\":1000}",
                                 label);
    expect_exhausted_reply(walk, "{\"kind\":\"thrown\",\"message\":\"bust\"}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":"
                           "\"30\"},\"resetAt\":1500}}",
                           "[{\"level\":\"warn\",\"message\":\"beta failed beta-large, and no chain entry is left to "
                           "serve " REQUESTED ": bust\"}]",
                           label);
}

static void a_missing_provider_is_skipped_without_a_call(void) {
    step_result answer = requested_step(TWO_ENTRIES, "[\"beta\"]");
    release_walk(expect_step(&answer, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                             "[{\"level\":\"warn\",\"message\":\"no running plugin provides alpha, which routing "
                             "chose to serve alpha-large\"}]",
                             1, "a_missing_provider_is_skipped_without_a_call"));
}

static void a_chain_of_missing_providers_never_calls_one(void) {
    step_result answer = requested_step(TWO_ENTRIES, "[\"gamma\"]");
    release_walk(expect_step(&answer,
                             NOT_RUNNING("the providers alpha, beta are not running, so nothing serves " REQUESTED
                                         ": start one of them"),
                             "[{\"level\":\"warn\",\"message\":\"no running plugin provides alpha, which routing "
                             "chose to serve alpha-large\"},"
                             "{\"level\":\"warn\",\"message\":\"no running plugin provides beta, which routing "
                             "chose to serve beta-large\"}]",
                             0, "a_chain_of_missing_providers_never_calls_one"));
}

static void an_empty_chain_asks_for_a_refresh_once_noticing_the_switch_only_after_it(void) {
    const char *label = "an_empty_chain_asks_for_a_refresh_once_noticing_the_switch_only_after_it";
    const char *switched = "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"}]";
    const char *noticed = "[{\"kind\":\"model_switched\",\"model\":\"" REQUESTED "\",\"text\":\"No provider "
                          "offers " REQUESTED ", and no default model is set to serve it.\"}]";
    step_result first = requested_step("{}", BOTH_RUNNING);
    release_walk(expect_noticed_step(&first, "{\"kind\":\"refreshModels\"}", switched, "[]", 0, label));
    step_result refreshed = first_step("{}", "{}", BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_noticed_step(&refreshed,
                                     "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,"
                                     "\"message\":\"no running provider offers a model for " REQUESTED "; log a "
                                     "provider in with host-cli action session alpha login or host-cli action session "
                                     "beta login, or set routing.modelMap in /home/settings.json\"}}",
                                     switched, noticed, 0, label));
}

static void a_refresh_finding_a_default_notices_the_switch_only_on_the_refreshed_step(void) {
    const char *label = "a_refresh_finding_a_default_notices_the_switch_only_on_the_refreshed_step";
    const char *switched = "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"}]";
    step_result first = requested_step("{}", BOTH_RUNNING);
    release_walk(expect_noticed_step(&first, "{\"kind\":\"refreshModels\"}", switched, "[]", 0, label));
    step_result refreshed = first_step("{}", DEFAULT_ENTRY, BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_noticed_step(
        &refreshed, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}", switched,
        "[{\"kind\":\"model_switched\",\"model\":\"" REQUESTED "\",\"text\":\"No provider offers " REQUESTED
        ", so the default model alpha-large serves it in its place.\"}]",
        1, label));
}

static void a_derived_primary_the_request_names_is_not_noticed_as_healed(void) {
    step_result answer = first_step("{}", DERIVED_DEFAULT, BOTH_RUNNING, "{\"model\":\"alpha-small\"}", 0);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-small\"}",
        "[{\"level\":\"info\",\"message\":\"routing alpha-small: healed\"}]", "[]", 1,
        "a_derived_primary_the_request_names_is_not_noticed_as_healed"));
}

/** Has `map`'s first entry throw on a request for `model`, then its second serve, checking the served step. */
static void expect_fallback_notice(const char *map, const char *model, const char *beta_call, const char *log,
                                   const char *notices, const char *label) {
    char request[64];
    snprintf(request, sizeof request, "{\"model\":\"%s\"}", model);
    step_result first = first_step("{}", map, BOTH_RUNNING, request, 0);
    forebay_walk *walk = expect_step(&first, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":"
                                             "\"alpha-large\"}", NULL, 1, label);
    step_result next = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"boom\"}");
    forebay_walk *second = expect_step(&next, beta_call, NULL, 1, label);
    step_result served = reported_step(second, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_noticed_step(&served, "{\"kind\":\"done\"}", log, notices, 0, label));
    release_walk(second);
    release_walk(walk);
}

static void a_fallback_to_the_same_model_at_another_provider_names_both_providers(void) {
    expect_fallback_notice(
        "{\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false},"
        "{\"provider\":\"beta\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false}]}",
        REQUESTED, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"alpha-large\"}",
        "[{\"level\":\"warn\",\"message\":\"alpha-large served " REQUESTED " in place of alpha-large\"}]",
        "[{\"kind\":\"fallback\",\"model\":\"" REQUESTED "\",\"text\":\"alpha's alpha-large could not serve " REQUESTED
        ", so beta's alpha-large answered in its place.\"}]",
        "a_fallback_to_the_same_model_at_another_provider_names_both_providers");
}

static void a_fallback_from_the_model_the_request_names_says_the_request(void) {
    expect_fallback_notice(TWO_ENTRIES, "alpha-large",
                           "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                           "[{\"level\":\"warn\",\"message\":\"beta-large served alpha-large in place of "
                           "alpha-large\"}]",
                           "[{\"kind\":\"fallback\",\"model\":\"alpha-large\",\"text\":\"alpha's alpha-large could not "
                           "serve the request, so beta's beta-large answered in its place.\"}]",
                           "a_fallback_from_the_model_the_request_names_says_the_request");
}

static void resolve_notices_are_info_lines(void) {
    step_result answer = requested_step(DERIVED_DEFAULT, BOTH_RUNNING);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-small\"}",
        "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"},"
        "{\"level\":\"info\",\"message\":\"routing " REQUESTED ": healed\"}]",
        "[{\"kind\":\"model_switched\",\"model\":\"" REQUESTED "\",\"text\":\"No provider offers " REQUESTED
        ", so the default model alpha-small serves it in its place.\"},"
        "{\"kind\":\"healed\",\"model\":\"" REQUESTED "\",\"text\":\"Routing picked alpha-small to serve " REQUESTED
        ", since the model map holds no choice for it that is still offered.\"}]",
        1, "resolve_notices_are_info_lines"));
}

static void a_switch_onto_a_chosen_default_is_noticed_alone(void) {
    step_result answer = requested_step(DEFAULT_ENTRY, BOTH_RUNNING);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}",
        "[{\"level\":\"info\",\"message\":\"routing " REQUESTED ": model_switched\"}]",
        "[{\"kind\":\"model_switched\",\"model\":\"" REQUESTED "\",\"text\":\"No provider offers " REQUESTED
        ", so the default model alpha-large serves it in its place.\"}]",
        1, "a_switch_onto_a_chosen_default_is_noticed_alone"));
}

static void a_healed_default_for_a_request_naming_no_model_names_the_request(void) {
    step_result answer = first_step("{}", DERIVED_DEFAULT, BOTH_RUNNING, "{}", 0);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-small\"}",
        "[{\"level\":\"info\",\"message\":\"routing : healed\"}]",
        "[{\"kind\":\"healed\",\"model\":\"\",\"text\":\"Routing picked alpha-small to serve the request, since the "
        "model map holds no choice for it that is still offered.\"}]",
        1, "a_healed_default_for_a_request_naming_no_model_names_the_request"));
}

static void a_refused_resolve_is_refused(void) {
    step_result answer = first_step("{\"nativeModelPattern\":\"(a|b)\"}", TWO_ENTRIES, BOTH_RUNNING,
                                       "{\"model\":\"" REQUESTED "\"}", 0);
    expect_refused(&answer, "a_refused_resolve_is_refused");
}

static void a_report_without_a_message_reads_as_none(void) {
    const char *label = "a_report_without_a_message_reads_as_none";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result thrown = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\"}");
    release_walk(expect_step(&thrown, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                             "[{\"level\":\"warn\",\"message\":\"alpha failed alpha-large, so the next chain entry "
                             "serves " REQUESTED ": no message given\"}]",
                             1, label));
    step_result before = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"streamFailed\",\"afterBytes\":false}");
    release_walk(expect_step(&before, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                             NULL, 1, label));
    step_result after = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"streamFailed\",\"afterBytes\":true}");
    release_walk(expect_step(&after,
                             "{\"kind\":\"endStream\",\"event\":{\"event\":\"error\",\"errorType\":\"api_error\","
                             "\"message\":\"no message given\"}}",
                             NULL, 0, label));
    release_walk(walk);
}

static void a_request_naming_no_model_takes_the_default_chain(void) {
    step_result answer = first_step("{}", DEFAULT_ENTRY, BOTH_RUNNING, "{}", 0);
    release_walk(expect_step(&answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}",
                             "[]", 1, "a_request_naming_no_model_takes_the_default_chain"));
}

static void refuses_a_malformed_call(void) {
    forebay_walk *walk = walk_calling_alpha("refuses_a_malformed_call");
    step_result unknown = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"vanished\"}");
    expect_malformed(&unknown, "step with a report kind the header does not name");
    step_result below = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"failure\",\"status\":99,\"headers\":{}}");
    expect_malformed(&below, "step with a report status below 100 and not 0");
    step_result above = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"failure\",\"status\":600,\"headers\":{}}");
    expect_malformed(&above, "step with a report status above 599");
    release_walk(walk);
}

static void the_same_walk_serves_two_reports(void) {
    const char *label = "the_same_walk_serves_two_reports";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result first = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"one\"}");
    step_result second = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"one\"}");
    forebay_walk *after_first = expect_step(&first, "{\"kind\":\"callProvider\",\"provider\":\"beta\","
                                            "\"model\":\"beta-large\"}", NULL, 1, label);
    forebay_walk *after_second = expect_step(&second, "{\"kind\":\"callProvider\",\"provider\":\"beta\","
                                             "\"model\":\"beta-large\"}", NULL, 1, label);
    release_walk(after_first);
    release_walk(after_second);
    release_walk(walk);
}

#define LIMITED_CATALOG                                                                                         \
    "{\"alpha\":{\"models\":{\"alpha-large\":{\"output\":8192}}},"                                         \
    "\"beta\":{\"models\":{\"alpha-large\":{\"output\":1},\"beta-large\":{\"output\":4096}}}}"
#define UNLIMITED_BETA_CATALOG \
    "{\"alpha\":{\"models\":{\"alpha-large\":{\"output\":8192}}},\"beta\":{\"models\":{\"beta-large\":{}}}}"
#define REQUEST_OF_REQUESTED "{\"model\":\"" REQUESTED "\"}"

/** Calls alpha over `catalog` and `profile`, then has alpha throw so beta is called, checking both calls. */
static void expect_outputs(const char *profile, const char *catalog, const char *alpha_call, const char *beta_call,
                           const char *label) {
    step_result first = first_step_over(profile, TWO_ENTRIES, catalog, BOTH_RUNNING, REQUEST_OF_REQUESTED, 0);
    forebay_walk *walk = expect_step(&first, alpha_call, "[]", 1, label);
    step_result next = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"boom\"}");
    release_walk(expect_step(&next, beta_call, NULL, 1, label));
    release_walk(walk);
}

static void each_call_carries_its_own_models_output_limit(void) {
    expect_outputs("{\"defaultOutput\":64000}", LIMITED_CATALOG,
                   "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\",\"output\":8192}",
                   "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\",\"output\":4096}",
                   "each_call_carries_its_own_models_output_limit");
}

static void a_model_without_a_limit_takes_the_profiles_default(void) {
    expect_outputs("{\"defaultOutput\":64000}", UNLIMITED_BETA_CATALOG,
                   "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\",\"output\":8192}",
                   "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\",\"output\":64000}",
                   "a_model_without_a_limit_takes_the_profiles_default");
}

static void a_profile_short_of_defaults_leaves_an_unlimited_model_without_one(void) {
    expect_outputs("{}", UNLIMITED_BETA_CATALOG,
                   "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\",\"output\":8192}",
                   "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                   "a_profile_short_of_defaults_leaves_an_unlimited_model_without_one");
}

static void an_answer_short_of_the_limit_is_filled_only_through_its_size(void) {
    const char *label = "an_answer_short_of_the_limit_is_filled_only_through_its_size";
    cJSON *profile_json = parsed("{\"defaultOutput\":64000}");
    cJSON *map_json = parsed(TWO_ENTRIES);
    cJSON *catalog_json = parsed(LIMITED_CATALOG);
    cJSON *providers_json = parsed(BOTH_RUNNING);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.model = REQUESTED;
    argument.login_command = LOGIN_COMMAND;
    argument.settings_file = SETTINGS_FILE;
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    answer.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_step_answer, storage);
    answer.has_output = 7;
    answer.output = 7;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = routing()->step(NULL, &argument, &answer, &refusal);
    if (status != SPISOR_OK || answer.kind != FOREBAY_STEP_CALL_PROVIDER || answer.has_output != 7 ||
        answer.output != 7) {
        support_failf(label, "status %d, kind %u, has_output %u, output %llu", (int)status, (unsigned)answer.kind,
                      (unsigned)answer.has_output, (unsigned long long)answer.output);
    }
    release_walk(answer.walk);
    routing()->release_step_answer(NULL, &answer);
    if (answer.has_output != 7) {
        support_fail(label, "the release wrote past the answer's size");
    }
    routing()->release_refusal(NULL, &refusal);
    routing_blocks_release();
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(catalog_json);
    cJSON_Delete(providers_json);
}

static void a_release_clears_the_output_limit(void) {
    const char *label = "a_release_clears_the_output_limit";
    cJSON *profile_json = parsed("{\"defaultOutput\":64000}");
    cJSON *map_json = parsed(TWO_ENTRIES);
    cJSON *providers_json = parsed(BOTH_RUNNING);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.model = REQUESTED;
    argument.login_command = LOGIN_COMMAND;
    argument.settings_file = SETTINGS_FILE;
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (routing()->step(NULL, &argument, &answer, &refusal) != SPISOR_OK || answer.has_output != 1) {
        support_fail(label, "the call provider step answered no output limit");
    }
    release_walk(answer.walk);
    routing()->release_step_answer(NULL, &answer);
    if (answer.has_output != 0 || answer.output != 0) {
        support_fail(label, "the release left the output limit set");
    }
    routing()->release_refusal(NULL, &refusal);
    routing_blocks_release();
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(providers_json);
}

/** A first step switching REQUESTED onto DEFAULT_ENTRY, which raises a notice, into `answer` as its size reaches. */
static spisor_status switched_step_into(forebay_step_answer *answer, spisor_refusal *refusal) {
    cJSON *profile_json = parsed("{}");
    cJSON *map_json = parsed(DEFAULT_ENTRY);
    cJSON *providers_json = parsed(BOTH_RUNNING);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.model = REQUESTED;
    argument.login_command = LOGIN_COMMAND;
    argument.settings_file = SETTINGS_FILE;
    spisor_status status = routing()->step(NULL, &argument, answer, refusal);
    routing_blocks_release();
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(providers_json);
    return status;
}

static void an_answer_short_of_the_notices_is_filled_only_through_its_size(void) {
    const char *label = "an_answer_short_of_the_notices_is_filled_only_through_its_size";
    static const forebay_notice planted = {99, "planted", "planted"};
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    answer.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_step_answer, output);
    answer.notices = &planted;
    answer.notice_count = 7;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = switched_step_into(&answer, &refusal);
    if (status != SPISOR_OK || answer.kind != FOREBAY_STEP_CALL_PROVIDER || answer.notices != &planted ||
        answer.notice_count != 7) {
        support_failf(label, "status %d, kind %u, notice_count %zu", (int)status, (unsigned)answer.kind,
                      answer.notice_count);
    }
    release_walk(answer.walk);
    routing()->release_step_answer(NULL, &answer);
    if (answer.notices != &planted || answer.notice_count != 7) {
        support_fail(label, "the release wrote past the answer's size");
    }
    routing()->release_refusal(NULL, &refusal);
}

static void an_answer_already_counting_notices_is_refused_as_not_empty(void) {
    const char *label = "an_answer_already_counting_notices_is_refused_as_not_empty";
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    answer.notice_count = 1;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = switched_step_into(&answer, &refusal);
    if (status != SPISOR_MALFORMED || refusal.detail == NULL || strstr(refusal.detail, "not empty") == NULL ||
        answer.walk != NULL || answer.notice_count != 1) {
        support_failf(label, "status %d, detail %s", (int)status, refusal.detail == NULL ? "" : refusal.detail);
    }
    release_walk(answer.walk);
    routing()->release_refusal(NULL, &refusal);
}

static void a_release_clears_the_notices(void) {
    const char *label = "a_release_clears_the_notices";
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (switched_step_into(&answer, &refusal) != SPISOR_OK || answer.notice_count != 1 ||
        answer.notices[0].kind != FOREBAY_NOTICE_MODEL_SWITCHED || strcmp(answer.notices[0].model, REQUESTED) != 0) {
        support_fail(label, "the switching step answered no model_switched notice for " REQUESTED);
    }
    release_walk(answer.walk);
    routing()->release_step_answer(NULL, &answer);
    if (answer.notices != NULL || answer.notice_count != 0) {
        support_fail(label, "the release left the notices set");
    }
    routing()->release_refusal(NULL, &refusal);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_stream_failing_after_bytes_ends_with_an_ir_error_event();
    a_stream_failing_before_bytes_falls_to_the_next_entry();
    a_fallback_stream_failing_after_bytes_counts_as_served();
    no_running_provider_passes_a_model_nobody_mapped_through();
    a_mapped_model_whose_provider_is_gone_is_refused_naming_it();
    a_model_a_provider_listed_before_it_left_is_refused_naming_it();
    a_model_whose_provider_left_falls_to_a_default_that_runs();
    a_decoded_pass_through_passes_through();
    a_served_first_entry_is_done_without_a_notice();
    a_thrown_entry_falls_through();
    a_fallback_serving_is_logged();
    the_last_entry_says_no_entry_is_left();
    a_plain_failure_is_answered_with_end_to_end_headers();
    a_failures_wait_is_answered_as_retry_after_rounded_up();
    a_failures_wait_replaces_the_retry_after_its_headers_hold();
    a_failure_naming_no_wait_keeps_its_headers();
    a_rate_limited_entry_falls_through();
    exhaustion_after_a_limit_answers_rate_limited();
    the_latest_reset_and_the_last_headers_are_kept();
    milliseconds_win_over_retry_after_in_a_report();
    a_missing_provider_is_skipped_without_a_call();
    a_chain_of_missing_providers_never_calls_one();
    an_empty_chain_asks_for_a_refresh_once_noticing_the_switch_only_after_it();
    a_refresh_finding_a_default_notices_the_switch_only_on_the_refreshed_step();
    a_derived_primary_the_request_names_is_not_noticed_as_healed();
    a_fallback_to_the_same_model_at_another_provider_names_both_providers();
    a_fallback_from_the_model_the_request_names_says_the_request();
    resolve_notices_are_info_lines();
    a_switch_onto_a_chosen_default_is_noticed_alone();
    a_healed_default_for_a_request_naming_no_model_names_the_request();
    a_refused_resolve_is_refused();
    the_same_walk_serves_two_reports();
    a_report_without_a_message_reads_as_none();
    a_request_naming_no_model_takes_the_default_chain();
    refuses_a_malformed_call();
    each_call_carries_its_own_models_output_limit();
    a_model_without_a_limit_takes_the_profiles_default();
    a_profile_short_of_defaults_leaves_an_unlimited_model_without_one();
    an_answer_short_of_the_limit_is_filled_only_through_its_size();
    a_release_clears_the_output_limit();
    an_answer_short_of_the_notices_is_filled_only_through_its_size();
    a_release_clears_the_notices();
    an_answer_already_counting_notices_is_refused_as_not_empty();
    return support_summary("routing_step_test");
}

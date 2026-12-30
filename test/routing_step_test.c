#include "support.h"

#include "spisor/definition.h"
#include "spisor/json_allocation.h"
#include "kept_servers.h"
#include "routing_blocks.h"

/**
 * @file
 * routing's step through its definition, one scenario per function: each call's structs are read from the JSON a
 * scenario writes, and each answer written back as the step and log JSON it expects, so a scenario reads as the
 * walk it describes. A walk is the library's handle, handed back as it came. A scenario's profile naming no
 * `defaultOutput` is handed in short of the defaults, so it declares none.
 */

#define REQUESTED "acme-large-1"
#define INTERFACE_COMMAND "host-cli ui"
#define SETTINGS_FILE "/home/settings.json"
static const char *settings_file = SETTINGS_FILE;
/** With what a scenario's application has another model picked, NULL for its own list. */
static const char *pick_model = NULL;
static uint32_t takes_model_id = 0;
/** Where a scenario's steps keep who served a model, NULL for nowhere; its folder and name live until the next one. */
static forebay_servers *servers = NULL;
#define TWO_ENTRIES                                                                                        \
    "{\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false}," \
    "{\"provider\":\"beta\",\"model\":\"beta-large\",\"name\":\"Beta Large\",\"derived\":false}]}"
#define BOTH_RUNNING "[\"alpha\",\"beta\"]"
#define NO_CATALOG "{}"
#define BOTH_OFFER "{\"alpha\":{\"models\":{\"my-large\":{}}},\"beta\":{\"models\":{\"my-large\":{}}}}"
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

/** The map entry of the models the provider gamma listed before it left, `model` the only one. */
#define GAMMA_LEFT(model) "\"$routing.gone\":[{\"provider\":\"gamma\",\"model\":\"" model "\",\"derived\":false}]"
#define UNANSWERED "\"$routing.unanswered\":[]"
#define UNANSWERED_YET(state) "\"$routing.unanswered\":[{\"provider\":\"\",\"model\":\"" state "\",\"derived\":false}]"
/** What a reply carries that only the user can end, as a client else repeats it for over a minute without a word. */
#define NO_RETRY ",\"headers\":{\"x-should-retry\":\"false\"}"
#define ALPHA_ALONE                                                                                              \
    "\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":false}]"
#define NOTHING_CHOSEN_FOR(name)                                                                                 \
    "no running provider offers a model for " name ": choose one in the interface, which " INTERFACE_COMMAND " opens, " \
    "then send the prompt again"
#define PICK_ANOTHER "pick another model in the application's own list"
#define PICK_AGAIN ": " PICK_ANOTHER ", then send the prompt again, or enable it, then close every window and start again"
#define NOBODY_OFFERS(model)                                                                                     \
    "no running provider offers " model ": " PICK_ANOTHER ", or sign in to a provider that offers it in the "    \
    "interface, which " INTERFACE_COMMAND " opens, then send the prompt again"
/** What a refusal ends with: how a provider of the session comes back, and what a model mapped to none of it needs. */
#define START_AGAIN ": close every window and start again"
#define MAP_AGAIN(which)                                                                                         \
    ": map the model to another provider in routing.modelMap of " SETTINGS_FILE                                  \
    ", then send the prompt again, or enable " which ", then close every window and start again"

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
    if (answer->reply_kind == FOREBAY_REPLY_PROXY_ERROR || answer->reply_kind == FOREBAY_REPLY_API_ERROR ||
        answer->reply_kind == FOREBAY_REPLY_INVALID_REQUEST) {
        cJSON_AddStringToObject(reply, "message", answer->message);
        if (answer->header_count > 0) {
            cJSON_AddItemToObject(reply, "headers", routing_pairs_json_of(answer->headers, answer->header_count));
        }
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
                                        "reply",  "endStream",   "done",          "estimateTokens",
                                        "answerHere", "askSession", "callOwnService", "answerOwnService", "listAccounts", "wait"};
    cJSON *step = cJSON_CreateObject();
    cJSON_AddStringToObject(step, "kind", answer->kind <= 13 ? kinds[answer->kind] : "(unknown)");
    if (answer->account != NULL) {
        cJSON_AddStringToObject(step, "account", answer->account);
    }
    if (answer->wait_milliseconds > 0) {
        cJSON_AddNumberToObject(step, "wait", answer->wait_milliseconds);
    }
    if (answer->kind == FOREBAY_STEP_CALL_PROVIDER || answer->kind == FOREBAY_STEP_LIST_ACCOUNTS) {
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
    static const char *const kinds[] = {"(none)", "model_switched", "healed", "fallback", "rate_limited",
                                        "provider_changed", "login_refused", "key_refused", "login_missing",
                                        "provider_unsure"};
    cJSON *notices = cJSON_CreateArray();
    for (size_t index = 0; index < answer->notice_count; index++) {
        const forebay_notice *notice = &answer->notices[index];
        cJSON *json = cJSON_CreateObject();
        cJSON_AddStringToObject(json, "kind", notice->kind < sizeof kinds / sizeof *kinds ? kinds[notice->kind] : "(unknown)");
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
    if (cJSON_GetObjectItemCaseSensitive(json, "nativeModelPattern") == NULL) {
        profile->native_model_pattern = "^acme-";
    }
    if (cJSON_GetObjectItemCaseSensitive(json, "defaultOutput") == NULL) {
        profile->size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_routing_profile, unserved_model_pattern);
    }
    return profile;
}

static uint32_t operation_named(const char *name) {
    static const char *const names[] = {"message", "countTokens", "otherPrompt", "answeredHere", "(unknown)"};
    for (uint32_t index = 0; name != NULL && index < sizeof names / sizeof names[0]; index++) {
        if (strcmp(names[index], name) == 0) {
            return FOREBAY_OPERATION_MESSAGE + index;
        }
    }
    return 0;
}

static uint32_t is_flagged(const cJSON *json, const char *name) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, name)) ? 1u : 0u;
}

/**
 * The session a scenario's request names as `session`: {<id>: {serving?, awaited?, next?, off?, reason}}, a text for why it
 * cannot be told, null for one not asked for, and a known one without a provider when the request names none.
 */
static const forebay_session_plan *session_of(const cJSON *request) {
    const cJSON *json = cJSON_GetObjectItemCaseSensitive(request, "session");
    forebay_session_plan *plan = routing_blocks_take(sizeof *plan);
    *plan = (forebay_session_plan)SPISOR_INIT(forebay_session_plan);
    plan->unknown = cJSON_GetStringValue(json);
    size_t count = cJSON_IsObject(json) ? (size_t)cJSON_GetArraySize(json) : 0;
    forebay_planned_provider *providers = count == 0 ? NULL : routing_blocks_take(count * sizeof *providers);
    const cJSON *planned = count == 0 ? NULL : json;
    const cJSON *item = NULL;
    size_t index = 0;
    cJSON_ArrayForEach(item, planned) {
        providers[index++] = (forebay_planned_provider){item->string, is_flagged(item, "serving"), is_flagged(item, "awaited"),
                                                        is_flagged(item, "next"), is_flagged(item, "off"), is_flagged(item, "unwanted"),
                                                        routing_text_of(item, "reason")};
    }
    plan->providers = providers;
    plan->provider_count = count;
    return cJSON_IsNull(json) ? NULL : plan;
}

/** What the last first step was resolved over, which a later step is handed as it stands unless a scenario changed it. */
static const char *standing_profile = "{}";
static const char *standing_map = "{}";
static const char *standing_catalog = NO_CATALOG;

/** What the map holds of each running provider, as `catalog` when a scenario names none: what is chosen is offered then. */
static cJSON *offered_as_mapped(const char *catalog, const cJSON *map, const cJSON *providers) {
    cJSON *offered = parsed(catalog);
    const cJSON *name = NULL;
    const cJSON *chain = NULL;
    if (strcmp(catalog, NO_CATALOG) != 0) {
        return offered;
    }
    cJSON_ArrayForEach(name, providers) {
        cJSON *models = cJSON_AddObjectToObject(cJSON_AddObjectToObject(offered, name->valuestring), "models");
        cJSON_ArrayForEach(chain, map) {
            const cJSON *entry = NULL;
            cJSON_ArrayForEach(entry, chain) {
                const char *model = routing_text_of(entry, "model");
                if (strcmp(routing_text_of(entry, "provider"), name->valuestring) == 0 && !cJSON_HasObjectItem(models, model)) {
                    cJSON_AddObjectToObject(models, model);
                }
            }
        }
    }
    return offered;
}

/** Has the scenario's record say that the request's `servedBy` answered its model last, or has it none. */
static void keep_server_of(const cJSON *request) {
    const char *provider = routing_text_of(request, "servedBy");
    char text[256];
    routing()->release_servers(NULL, servers);
    servers = NULL;
    if (provider == NULL) {
        return;
    }
    char *folder = support_scratch();
    char *file = support_join(folder, "served.json");
    free(folder);
    snprintf(text, sizeof text, "{\"format\":1,\"served\":{\"%s\":{\"provider\":\"%s\",\"at\":0}}}", routing_text_of(request, "model"), provider);
    support_write(file, text);
    servers = servers_from(file);
    free(file);
}

static step_result first_step_over(const char *profile, const char *map, const char *catalog, const char *providers,
                                   const char *request, int refreshed) {
    standing_profile = profile;
    standing_map = map;
    standing_catalog = catalog;
    cJSON *profile_json = parsed(profile);
    cJSON *map_json = parsed(map);
    cJSON *providers_json = parsed(providers);
    cJSON *catalog_json = offered_as_mapped(catalog, map_json, providers_json);
    cJSON *request_json = parsed(request);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.model = routing_text_of(request_json, "model");
    argument.pass_through = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(request_json, "passThrough")) ? 1u : 0u;
    argument.operation = operation_named(routing_text_of(request_json, "operation"));
    keep_server_of(request_json);
    argument.servers = servers;
    argument.session = session_of(request_json);
    argument.refreshed = (uint32_t)refreshed;
    argument.interface_command = INTERFACE_COMMAND;
    argument.settings_file = settings_file;
    argument.pick_model = pick_model;
    argument.takes_model_id = takes_model_id;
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
    static const char *const kinds[] = {"response", "streamed", "streamFailed", "thrown", "failure", "unasked", "accounts", "waited"};
    for (uint32_t index = 0; kind != NULL && index < 8; index++) {
        if (strcmp(kinds[index], kind) == 0) {
            return FOREBAY_REPORT_RESPONSE + index;
        }
    }
    return 99;
}

/** A scenario's accounts, [{id, available?, availableAt?}]. */
static const forebay_provider_account *accounts_of(const cJSON *json, size_t *count) {
    *count = (size_t)cJSON_GetArraySize(json);
    forebay_provider_account *accounts = *count == 0 ? NULL : routing_blocks_take(*count * sizeof *accounts);
    for (size_t index = 0; index < *count; index++) {
        const cJSON *item = cJSON_GetArrayItem(json, (int)index);
        const cJSON *at = cJSON_GetObjectItemCaseSensitive(item, "availableAt");
        accounts[index] = (forebay_provider_account){routing_text_of(item, "id"), NULL, is_flagged(item, "available"),
                                                     cJSON_IsNumber(at) ? 1u : 0u, cJSON_IsNumber(at) ? at->valuedouble : 0};
    }
    return accounts;
}

static void read_report(const cJSON *json, forebay_report *report) {
    report->account = routing_text_of(json, "account");
    report->accounts = accounts_of(cJSON_GetObjectItemCaseSensitive(json, "accounts"), &report->account_count);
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

/** A later step over the standing map, with the report, or for a NULL one after the models were asked for anew. */
static step_result reported_step(const forebay_walk *walk, const char *providers, const char *report) {
    cJSON *providers_json = parsed(providers);
    cJSON *profile_json = parsed(standing_profile);
    cJSON *map_json = parsed(standing_map);
    cJSON *catalog_json = offered_as_mapped(standing_catalog, map_json, providers_json);
    cJSON *report_json = report == NULL ? NULL : parsed(report);
    forebay_report read = SPISOR_INIT(forebay_report);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.walk = walk;
    argument.refreshed = report == NULL;
    argument.servers = servers;
    argument.pick_model = pick_model;
    argument.takes_model_id = takes_model_id;
    if (report != NULL) {
        read_report(report_json, &read);
        argument.report = &read;
    }
    step_result result = step_with(&argument);
    cJSON_Delete(providers_json);
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(catalog_json);
    cJSON_Delete(report_json);
    return result;
}

/** @implNote cJSON_Compare finds only the first of a repeated name, so what holds one is the same when it reads the same. */
static int is_same_json(const cJSON *actual, const cJSON *wanted) {
    char *actual_text = cJSON_PrintUnformatted(actual);
    char *wanted_text = cJSON_PrintUnformatted(wanted);
    int same = cJSON_Compare(actual, wanted, 1) ||
               (actual_text != NULL && wanted_text != NULL && strcmp(actual_text, wanted_text) == 0);
    cJSON_free(actual_text);
    cJSON_free(wanted_text);
    return same;
}

static void expect_json(const cJSON *actual, const char *expected, const char *name, const char *label) {
    cJSON *wanted = cJSON_Parse(expected);
    if (wanted == NULL || !is_same_json(actual, wanted)) {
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

#define CALL_ALPHA "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}"

static forebay_walk *walk_calling_alpha(const char *label) {
    step_result first = requested_step(TWO_ENTRIES, BOTH_RUNNING);
    return expect_step(&first, CALL_ALPHA, "[]", 1, label);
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

/** Expects a 503 of `message` with `headers`, logged after the lines `earlier`, a JSON list's text without its brackets. */
static void expect_503(step_result *answer, const char *earlier, const char *message, const char *headers,
                       const char *label) {
    char step[1024];
    char log[1536];
    snprintf(step, sizeof step, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"%s\"%s}}",
             message, headers);
    snprintf(log, sizeof log, "[%s%s{\"level\":\"warn\",\"message\":\"refused: %s\"}]", earlier,
             earlier[0] == '\0' ? "" : ",", message);
    release_walk(expect_step(answer, step, log, 0, label));
}

/** Expects a 503 only the user can end. */
static void expect_unserved(step_result *answer, const char *earlier, const char *message, const char *label) {
    expect_503(answer, earlier, message, NO_RETRY, label);
}

/** Expects a 503 that trying again may end. */
static void expect_unserved_yet(step_result *answer, const char *earlier, const char *message, const char *label) {
    expect_503(answer, earlier, message, "", label);
}

static void only_a_session_with_no_provider_and_no_map_goes_upstream(void) {
    const char *label = "only_a_session_with_no_provider_and_no_map_goes_upstream";
    static const char *const MAPS[] = {"{}", "{\"large\":[],\"default\":[]}"};
    static const char *const REQUESTS[] = {"{\"model\":\"" REQUESTED "\"}", "{}",
                                           "{\"model\":\"" REQUESTED "\",\"operation\":\"countTokens\"}",
                                           "{\"operation\":\"otherPrompt\"}",
                                           "{\"operation\":\"answeredHere\"}"};
    for (size_t map = 0; map < sizeof MAPS / sizeof MAPS[0]; map++) {
        for (size_t request = 0; request < sizeof REQUESTS / sizeof REQUESTS[0]; request++) {
            step_result answer = first_step("{}", MAPS[map], "[]", REQUESTS[request], 0);
            release_walk(expect_step(&answer, "{\"kind\":\"passThrough\"}", "[]", 0, label));
        }
    }
}

#define PLANNED(session) "{\"model\":\"" REQUESTED "\",\"session\":" session "}"
#define STARTING "\"far\":{\"awaited\":true,\"reason\":\"the c layer is starting\"}"
#define GIVEN_UP "\"near\":{\"reason\":\"the c layer ended 4 times\"}"
#define FROM_NEXT_ON "\"new\":{\"next\":true,\"reason\":\"enabled at noon\"}"

/** @implNote A host that hands nothing gets no upstream, so one that forgets to ask leaks no prompt. */
static void the_session_is_asked_for_before_a_request_goes_upstream_or_is_refused(void) {
    const char *label = "the_session_is_asked_for_before_a_request_goes_upstream_or_is_refused";
    static const char *const OPERATIONS[] = {"message", "countTokens", "otherPrompt", "answeredHere"};
    for (size_t index = 0; index < sizeof OPERATIONS / sizeof OPERATIONS[0]; index++) {
        char request[128];
        snprintf(request, sizeof request, "{\"model\":\"" REQUESTED "\",\"operation\":\"%s\",\"session\":null}", OPERATIONS[index]);
        step_result answer = first_step("{}", "{}", "[]", request, 0);
        release_walk(expect_step(&answer, "{\"kind\":\"askSession\"}", "[]", 0, label));
    }
    step_result refused = first_step("{}", "{" ALPHA_ALONE "}", "[]", PLANNED("null"), 0);
    release_walk(expect_step(&refused, "{\"kind\":\"askSession\"}", "[]", 0, label));
    step_result served = first_step("{}", TWO_ENTRIES, BOTH_RUNNING, PLANNED("null"), 0);
    release_walk(expect_step(&served, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}", "[]", 1, label));
    step_result passed = first_step("{}", "{}", "[]", "{\"passThrough\":true,\"session\":null}", 0);
    release_walk(expect_step(&passed, "{\"kind\":\"passThrough\"}", "[]", 0, label));
}

static void a_provider_enabled_for_the_next_session_keeps_no_prompt(void) {
    step_result answer = first_step("{}", "{}", "[]", PLANNED("{" FROM_NEXT_ON "}"), 0);
    release_walk(expect_step(&answer, "{\"kind\":\"passThrough\"}", "[]", 0, "a_provider_enabled_for_the_next_session_keeps_no_prompt"));
}

static void a_provider_that_may_still_come_keeps_every_prompt_and_is_waited_for(void) {
    const char *label = "a_provider_that_may_still_come_keeps_every_prompt_and_is_waited_for";
    const char *yet = "the provider far is not there yet, as the c layer is starting, so nothing serves " REQUESTED
                      ": try again shortly";
    step_result message = first_step("{}", "{}", "[]", PLANNED("{" STARTING "," GIVEN_UP "}"), 0);
    expect_unserved_yet(&message, "", yet, label);
    step_result counted = first_step("{}", "{}", "[]", "{\"model\":\"" REQUESTED "\",\"operation\":\"countTokens\",\"session\":{" STARTING "}}", 0);
    expect_unserved_yet(&counted, "", yet, label);
    step_result two = first_step("{}", "{}", "[]", PLANNED("{" STARTING ",\"other\":{\"serving\":true,\"reason\":\"it serves\"}}"), 0);
    expect_unserved_yet(&two, "", "the providers far, other are not there yet, so nothing serves "
                        REQUESTED ": try again shortly", label);
    step_result batch = first_step("{}", "{}", "[]", "{\"operation\":\"otherPrompt\",\"session\":{" STARTING "}}", 0);
    release_walk(expect_step(&batch, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"invalidRequest\",\"status\":400,\"message\":"
                 "\"this session's models are served by its providers, which take no batch and no other request of this kind, and "
                 "its prompt is not sent to the upstream: send it to /v1/messages\"}}", "[]", 0, label));
    step_result listing = first_step("{}", "{}", "[]", "{\"operation\":\"answeredHere\",\"session\":{" STARTING "}}", 0);
    release_walk(expect_step(&listing, "{\"kind\":\"answerHere\"}", "[]", 0, label));
}

static void a_provider_that_will_not_come_keeps_every_prompt_and_says_why(void) {
    const char *label = "a_provider_that_will_not_come_keeps_every_prompt_and_says_why";
    step_result alone = first_step("{}", "{}", "[]", PLANNED("{" GIVEN_UP "}"), 0);
    expect_unserved(&alone, "", "the provider near is not running, as the c layer ended 4 times, so nothing serves " REQUESTED START_AGAIN, label);
    step_result beside = first_step("{}", "{}", "[]", PLANNED("{" GIVEN_UP "," FROM_NEXT_ON "}"), 0);
    expect_unserved(&beside, "", "the provider near is not running, as the c layer ended 4 times, so nothing serves " REQUESTED START_AGAIN, label);
}

#define SWITCHED_OFF(id) "\"" id "\":{\"off\":true,\"reason\":\"it is switched off\"}"
#define SWITCH_ON(which) ": switch " which " on again or choose another model in the interface, which " INTERFACE_COMMAND " opens"

/** One the user switched off still runs, so what brings it back is the switch and no new session. */
static void a_provider_that_is_switched_off_keeps_every_prompt_and_says_how_to_go_on(void) {
    const char *label = "a_provider_that_is_switched_off_keeps_every_prompt_and_says_how_to_go_on";
    step_result alone = first_step("{}", "{}", "[]", PLANNED("{" SWITCHED_OFF("alpha") "," GIVEN_UP "}"), 1);
    expect_unserved(&alone, "", "the provider alpha is switched off, so nothing serves " REQUESTED SWITCH_ON("it"), label);
    step_result two = first_step("{}", "{}", "[]", PLANNED("{" SWITCHED_OFF("alpha") "," SWITCHED_OFF("beta") "}"), 1);
    expect_unserved(&two, "",
                    "the providers alpha, beta are switched off, so nothing serves " REQUESTED SWITCH_ON("one of them"), label);
    step_result twins = first_step("{}", "{}", "[]", PLANNED("{" SWITCHED_OFF("alpha") "," SWITCHED_OFF("alpha") "}"), 1);
    expect_unserved(&twins, "", "the provider alpha is switched off, so nothing serves " REQUESTED SWITCH_ON("it"), label);
    step_result mapped = first_step("{}", "{" ALPHA_ALONE "}", "[\"beta\"]",
                                    PLANNED("{" SWITCHED_OFF("alpha") ",\"beta\":{\"serving\":true,\"reason\":\"it serves\"}}"), 1);
    expect_unserved(&mapped, "", "the provider alpha is switched off, so nothing serves " REQUESTED SWITCH_ON("it"), label);
    step_result behind = first_step("{}", TWO_ENTRIES, "[\"beta\"]", PLANNED("{" SWITCHED_OFF("alpha") "}"), 1);
    release_walk(expect_step(&behind, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}",
                             "[{\"level\":\"warn\",\"message\":\"no running plugin provides alpha, which routing "
                             "chose to serve alpha-large\"}]",
                             1, label));
}

/** Where the model map is in no file meant for the user, only the interface is named. */
static void without_a_settings_file_the_interface_alone_is_named(void) {
    const char *label = "without_a_settings_file_the_interface_alone_is_named";
    settings_file = NULL;
    step_result nobody = requested_step("{" ALPHA_ALONE "}", "[]");
    expect_unserved(&nobody, "",
                    "the provider alpha is not running, so nothing serves " REQUESTED
                    ": map the model to another provider in the interface, which " INTERFACE_COMMAND
                    " opens, then send the prompt again, or enable it, then close every window and start again",
                    label);
    step_result none = first_step("{}", "{}", "[\"beta\"]", "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_noticed_step(&none,
                             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"" NOTHING_CHOSEN_FOR(REQUESTED) "\"" NO_RETRY "}}",
                             "[]", "[]",
                             0, label));
    settings_file = SETTINGS_FILE;
}

static void a_session_that_cannot_be_told_keeps_every_prompt(void) {
    const char *label = "a_session_that_cannot_be_told_keeps_every_prompt";
    step_result answer = first_step("{}", "{}", "[]", PLANNED("\"the record cannot be read\""), 0);
    expect_unserved(&answer, "", "it cannot be told which providers this session has, as the record cannot be read, so nothing serves "
                    REQUESTED START_AGAIN, label);
}

/** Of a mapped model's own provider the session's word is told, and one that may still come may offer what no other does. */
static void a_model_nothing_serves_is_refused_as_its_provider_stands(void) {
    const char *label = "a_model_nothing_serves_is_refused_as_its_provider_stands";
    step_result mapped = first_step("{}", "{" ALPHA_ALONE "}", "[]",
                                    PLANNED("{\"alpha\":{\"reason\":\"it did not start\"}," GIVEN_UP "}"), 0);
    expect_unserved(&mapped, "", "the provider alpha is not running, as it did not start, so nothing serves " REQUESTED START_AGAIN, label);
    step_result unplanned = first_step("{}", "{" ALPHA_ALONE "}", "[]", PLANNED("{" GIVEN_UP "}"), 0);
    expect_unserved(&unplanned, "", "the provider alpha is not running, so nothing serves " REQUESTED MAP_AGAIN("it"), label);
    step_result awaited = first_step("{}", "{}", "[\"beta\"]", PLANNED("{" STARTING ",\"beta\":{\"serving\":true,\"reason\":\"it serves\"}}"), 1);
    expect_unserved_yet(&awaited, "", "the provider far is not there yet, as the c layer is starting, so nothing serves "
                        REQUESTED ": try again shortly", label);
}

/** @implNote Sent upstream, the request and its prompt would reach a vendor the user did not choose for it. */
/** A provider that left or has yet to answer is told of as that, though its layer serves on. */
static void what_the_session_saw_of_a_provider_counts_before_its_layer(void) {
    const char *label = "what_the_session_saw_of_a_provider_counts_before_its_layer";
    step_result left = first_step("{}", "{" GAMMA_LEFT(REQUESTED) "}", "[]",
                                  PLANNED("{\"gamma\":{\"serving\":true,\"reason\":\"it serves\"}}"), 1);
    expect_unserved(&left, "",
                    "the provider gamma is not running, so nothing serves " REQUESTED START_AGAIN, label);
    step_result asking = first_step("{}", "{" UNANSWERED "}", "[]",
                                    PLANNED("{" GIVEN_UP ",\"gamma\":{\"serving\":true,\"reason\":\"it serves\"}}"), 1);
    expect_unserved_yet(&asking, "",
                        "a provider has not answered yet which models it serves, so nothing serves " REQUESTED
                        ": try again shortly",
                        label);
}

static void a_mapped_model_whose_provider_is_gone_is_refused_naming_it(void) {
    const char *label = "a_mapped_model_whose_provider_is_gone_is_refused_naming_it";
    step_result by_slot = requested_step("{" ALPHA_ALONE "}", "[]");
    expect_unserved(&by_slot, "",
                    "the provider alpha is not running, so nothing serves " REQUESTED MAP_AGAIN("it"),
                    label);
    step_result by_id = first_step("{}", "{" ALPHA_ALONE "}", "[]", "{\"model\":\"alpha-large\"}", 0);
    expect_unserved(&by_id, "",
                    "the provider alpha is not running, so nothing serves alpha-large" PICK_AGAIN, label);
    step_result by_default = first_step("{}", DEFAULT_ENTRY, "[]", "{\"model\":\"unknown\"}", 0);
    expect_unserved(&by_default, "",
                    "the provider alpha is not running, so nothing serves unknown" PICK_AGAIN, label);
}

static void a_model_of_no_slot_is_refused_while_another_is_mapped(void) {
    const char *label = "a_model_of_no_slot_is_refused_while_another_is_mapped";
    step_result other = first_step("{}", "{" ALPHA_ALONE "}", "[]", "{\"model\":\"acme-small-1\"}", 0);
    expect_unserved(&other, "",
                    "the provider alpha is not running, so nothing serves acme-small-1" MAP_AGAIN("it"), label);
    step_result unnamed = first_step("{}", "{" ALPHA_ALONE "}", "[]", "{}", 0);
    expect_unserved(&unnamed, "",
                    "the provider alpha is not running, so nothing serves the request" MAP_AGAIN("it"), label);
}

static void a_provider_that_left_keeps_every_model_from_the_upstream(void) {
    const char *label = "a_provider_that_left_keeps_every_model_from_the_upstream";
    static const char NOT_RUNNING[] =
        "the provider gamma is not running, so nothing serves " REQUESTED START_AGAIN;
    step_result listed = requested_step("{" GAMMA_LEFT(REQUESTED) "}", "[]");
    expect_unserved(&listed, "", NOT_RUNNING, label);
    step_result unlisted = requested_step("{" GAMMA_LEFT("other-1") "}", "[]");
    expect_unserved(&unlisted, "", NOT_RUNNING, label);
    step_result of_none = requested_step("{" GAMMA_LEFT("") "}", "[]");
    expect_unserved(&of_none, "", NOT_RUNNING, label);
    step_result nameless = requested_step("{\"$routing.gone\":[]}", "[]");
    expect_unserved(&nameless, "",
                    "the provider this session had is not running, so nothing serves " REQUESTED START_AGAIN,
                    label);
}

static void a_provider_that_left_is_named_beside_one_that_runs(void) {
    const char *label = "a_provider_that_left_is_named_beside_one_that_runs";
    step_result unrefreshed = requested_step("{" GAMMA_LEFT(REQUESTED) "}", BOTH_RUNNING);
    release_walk(expect_step(&unrefreshed, "{\"kind\":\"refreshModels\"}", "[]", 0, label));
    step_result refreshed =
        first_step("{}", "{" GAMMA_LEFT("other-1") "}", BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    expect_unserved(&refreshed, "",
                    "the provider gamma is not running, so nothing serves " REQUESTED START_AGAIN,
                    label);
}

static void a_provider_that_has_not_answered_is_waited_for_once_then_named_so(void) {
    const char *label = "a_provider_that_has_not_answered_is_waited_for_once_then_named_so";
    const char *request = "{\"model\":\"" REQUESTED "\"}";
    step_result first = requested_step("{" UNANSWERED "}", "[]");
    release_walk(expect_step(&first, "{\"kind\":\"refreshModels\"}", "[]", 0, label));
    step_result nameless = first_step("{}", "{" UNANSWERED "}", "[]", request, 1);
    expect_unserved_yet(&nameless, "",
                    "a provider has not answered yet which models it serves, so nothing serves " REQUESTED
                    ": try again shortly",
                    label);
    step_result mapped = first_step("{}", "{" ALPHA_ALONE "," UNANSWERED "}", "[\"beta\"]", request, 1);
    expect_unserved_yet(&mapped, "",
                    "the provider alpha has not answered yet which models it serves, so nothing serves " REQUESTED
                    ": try again shortly",
                    label);
    step_result served = requested_step("{" ALPHA_ALONE "," UNANSWERED "}", BOTH_RUNNING);
    release_walk(expect_step(&served, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}",
                             "[]", 1, label));
}

/** Past its wait a provider that never answered is no reason to try again: the client would, for over a minute. */
static void a_provider_silent_past_its_wait_is_the_users_to_end(void) {
    const char *label = "a_provider_silent_past_its_wait_is_the_users_to_end";
    const char *request = "{\"model\":\"" REQUESTED "\"}";
    step_result nameless = first_step("{}", "{" UNANSWERED_YET("silent") "}", "[]", request, 1);
    expect_unserved(&nameless, "",
                    "a provider has not answered which models it serves, so nothing serves " REQUESTED
                    ": see why in the log, then close every window and start again",
                    label);
    step_result mapped =
        first_step("{}", "{" ALPHA_ALONE "," UNANSWERED_YET("silent") "}", "[\"beta\"]", request, 1);
    expect_unserved(&mapped, "",
                    "the provider alpha has not answered which models it serves, so nothing serves " REQUESTED
                    ": see why in the log, then close every window and start again",
                    label);
}

/** Expects a request over `map` and `catalog` with alpha running, or beta too, to call `calls` or wait for the round. */
static void expect_while_asking(const char *map, const char *catalog, const char *providers, const char *model,
                                int refreshed, const char *step, const char *label) {
    char request[128];
    snprintf(request, sizeof request, "{\"model\":\"%s\"}", model);
    step_result answer = first_step_over("{}", map, catalog, providers, request, refreshed);
    forebay_walk *walk = answer.walk;
    expect_step(&answer, step, NULL, walk != NULL, label);
    release_walk(walk);
}

#define ASKING UNANSWERED_YET("asking")
#define CALLS_ALPHA(model) "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"" model "\"}"
#define WAITS "{\"kind\":\"refreshModels\"}"
#define ALPHA_OFFERS "{\"alpha\":{\"models\":{\"alpha-large\":{}}}}"
#define ALPHA_DERIVED                                                                                            \
    "\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":\"Alpha Large\",\"derived\":true}]"
#define ALPHA_THEN_BETA                                                                                          \
    "\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"derived\":false},"                             \
    "{\"provider\":\"beta\",\"model\":\"beta-large\",\"derived\":false}]"

static void a_model_whose_provider_answered_waits_for_no_other(void) {
    const char *label = "a_model_whose_provider_answered_waits_for_no_other";
    static const char ALPHA[] = "[\"alpha\"]";
    expect_while_asking("{" ALPHA_ALONE "," ASKING "}", ALPHA_OFFERS, ALPHA, REQUESTED, 0, CALLS_ALPHA("alpha-large"), label);
    expect_while_asking("{" ALPHA_DERIVED "," ASKING "}", ALPHA_OFFERS, ALPHA, "alpha:alpha-large", 0, CALLS_ALPHA("alpha-large"), label);
}

/** What the provider still asked may answer decides these, so an answer given before it would change with luck. */
static void a_model_another_answer_may_move_waits_for_the_round_once(void) {
    const char *label = "a_model_another_answer_may_move_waits_for_the_round_once";
    static const char ALPHA[] = "[\"alpha\"]";
    expect_while_asking("{" ALPHA_DERIVED "," ASKING "}", ALPHA_OFFERS, ALPHA, REQUESTED, 0, WAITS, label);
    expect_while_asking("{" ALPHA_DERIVED "," ASKING "}", ALPHA_OFFERS, ALPHA, REQUESTED, 1, CALLS_ALPHA("alpha-large"), label);
    expect_while_asking("{" ALPHA_THEN_BETA "," ASKING "}", ALPHA_OFFERS, ALPHA, REQUESTED, 0, WAITS, label);
    expect_while_asking("{" ALPHA_ALONE "," ASKING "}", "{\"beta\":{\"models\":{\"" REQUESTED "\":{}}}}", "[\"beta\"]", REQUESTED, 0, WAITS, label);
}

/** Expects no word of another provider in the step's log and notices. */
static void expect_no_change_told(const step_result *result, const char *label) {
    char *log = cJSON_PrintUnformatted(result->log);
    char *notices = cJSON_PrintUnformatted(result->notices);
    if (result->status != SPISOR_OK || strstr(log, "served before") != NULL ||
        strstr(notices, "provider_changed") != NULL) {
        support_failf(label, "told of a change: %s %s", log, notices);
    }
    cJSON_free(log);
    cJSON_free(notices);
}

/** Expects alpha to be called and its answer to be told of to nobody. */
static void expect_served_untold(step_result *first, const char *label) {
    forebay_walk *walk = expect_step(first, CALLS_ALPHA("alpha-large"), "[]", 1, label);
    step_result answered = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_step(&answered, "{\"kind\":\"done\"}", "[]", 0, label));
    release_walk(walk);
}

/** Two providers offer it and the user mapped it to neither: which one serves it is told when it changes, and only then. */
static void a_model_that_moves_to_another_provider_is_told_of(void) {
    const char *label = "a_model_that_moves_to_another_provider_is_told_of";
    static const char MOVED[] =
        "[{\"kind\":\"provider_changed\",\"model\":\"alpha-large\",\"text\":\"forebay: The provider of a model changed: alpha "
        "answers alpha-large now, which beta answered before. Put the model in a slot of the model map to keep it at one.\"}]";
    static const char LOG[] = "[{\"level\":\"info\",\"message\":\"alpha serves alpha-large, which beta served before\"}]";
    static const char FROM_BETA[] = "{\"model\":\"alpha-large\",\"servedBy\":\"beta\"}";
    step_result moved = first_step_over("{}", "{}", ALPHA_OFFERS, BOTH_RUNNING, FROM_BETA, 0);
    forebay_walk *walk = expect_noticed_step(&moved, CALLS_ALPHA("alpha-large"), LOG, MOVED, 1, label);
    step_result answered = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_step(&answered, "{\"kind\":\"done\"}", "[]", 0, label));
    release_walk(walk);
    step_result kept = first_step_over("{}", "{}", ALPHA_OFFERS, BOTH_RUNNING,
                                       "{\"model\":\"alpha-large\",\"servedBy\":\"alpha\"}", 0);
    expect_served_untold(&kept, label);
    step_result mapped = first_step_over("{}", "{" ALPHA_ALONE "}", ALPHA_OFFERS, BOTH_RUNNING, FROM_BETA, 0);
    expect_served_untold(&mapped, label);
    step_result counted =
        first_step_over("{}", "{}", ALPHA_OFFERS, BOTH_RUNNING,
                        "{\"model\":\"alpha-large\",\"servedBy\":\"beta\",\"operation\":\"countTokens\"}", 0);
    release_walk(expect_step(&counted, "{\"kind\":\"estimateTokens\"}", NULL, 0, label));
}

/** The chain's first entry is asked at every request, and only one that answers has taken the model over. */
static void a_model_the_same_fallback_serves_again_has_not_moved(void) {
    const char *label = "a_model_the_same_fallback_serves_again_has_not_moved";
    static const char DERIVED[] = "{\"large\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"derived\":true},"
                                  "{\"provider\":\"beta\",\"model\":\"beta-large\",\"derived\":true}]}";
    static const char FROM_BETA[] = "{\"model\":\"" REQUESTED "\",\"servedBy\":\"beta\"}";
    static const char *const RUNNING[] = {BOTH_RUNNING, "[\"beta\"]"};
    for (size_t index = 0; index < 2; index++) {
        step_result first = first_step("{}", DERIVED, RUNNING[index], FROM_BETA, 0);
        expect_no_change_told(&first, label);
        forebay_walk *walk = first.walk;
        discard_result_json(&first);
        if (index == 0) {
            step_result limited = reported_step(walk, RUNNING[index], "{\"kind\":\"failure\",\"status\":429,\"now\":1000}");
            expect_no_change_told(&limited, label);
            discard_result_json(&limited);
            release_walk(walk);
            walk = limited.walk;
        }
        step_result answered = reported_step(walk, RUNNING[index], "{\"kind\":\"response\"}");
        expect_no_change_told(&answered, label);
        discard_result_json(&answered);
        release_walk(walk);
    }
}

static void what_the_proxy_answers_itself_goes_upstream_from_a_bare_session_alone(void) {
    static const char *const MAPS[] = {"{}", "{" ALPHA_ALONE "}", "{" GAMMA_LEFT("x") "}", "{" UNANSWERED "}",
                                       "{\"$routing.unreadable\":[{\"provider\":\"\",\"model\":\"why\",\"derived\":false}]}"};
    static const char *const RUNNING[] = {BOTH_RUNNING, "[]", "[]", "[]", "[]"};
    for (size_t index = 0; index < sizeof MAPS / sizeof MAPS[0]; index++) {
        step_result answer = first_step("{}", MAPS[index], RUNNING[index], "{\"operation\":\"answeredHere\"}", 0);
        release_walk(expect_step(&answer, "{\"kind\":\"answerHere\"}", "[]", 0,
                                 "what_the_proxy_answers_itself_goes_upstream_from_a_bare_session_alone"));
    }
}

static void an_unreadable_map_refuses_every_prompt_saying_why(void) {
    static const char *const REQUESTS[] = {"{\"model\":\"" REQUESTED "\"}",
                                           "{\"model\":\"" REQUESTED "\",\"operation\":\"countTokens\"}",
                                           "{\"operation\":\"otherPrompt\"}"};
    static const char *const RUNNING[] = {"[]", BOTH_RUNNING};
    for (size_t index = 0; index < 6; index++) {
        step_result answer = first_step(
            "{}", "{\"$routing.unreadable\":[{\"provider\":\"\",\"model\":\"the map holds large twice\",\"derived\":false}]}",
            RUNNING[index % 2], REQUESTS[index / 2], 0);
        release_walk(expect_step(&answer,
                                 "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"no request is "
                                 "routed, since the map holds large twice: repair it in " SETTINGS_FILE
                                 ", then send the prompt again\"" NO_RETRY "}}",
                                 "[]", 0, "an_unreadable_map_refuses_every_prompt_saying_why"));
    }
}

static void a_count_of_a_served_model_is_estimated_and_logged_so(void) {
    const char *label = "a_count_of_a_served_model_is_estimated_and_logged_so";
    const char *count = "{\"model\":\"" REQUESTED "\",\"operation\":\"countTokens\"}";
    step_result served = first_step("{}", TWO_ENTRIES, BOTH_RUNNING, count, 0);
    release_walk(expect_step(&served, "{\"kind\":\"estimateTokens\"}",
                             "[{\"level\":\"info\",\"message\":\"the tokens of a request for " REQUESTED
                             " are estimated here, since no provider counts them\"}]",
                             0, label));
    step_result gone = first_step("{}", "{" ALPHA_ALONE "}", "[]", count, 0);
    expect_unserved(&gone, "",
                    "the provider alpha is not running, so nothing serves " REQUESTED MAP_AGAIN("it"),
                    label);
}

static void another_prompt_is_refused_in_every_session_but_a_bare_one(void) {
    static const char *const MAPS[] = {"{}", "{" ALPHA_ALONE "}", "{" GAMMA_LEFT("x") "}", "{" UNANSWERED "}"};
    static const char *const RUNNING[] = {BOTH_RUNNING, "[]", "[]", "[]"};
    for (size_t index = 0; index < sizeof MAPS / sizeof MAPS[0]; index++) {
        step_result answer = first_step("{}", MAPS[index], RUNNING[index], "{\"operation\":\"otherPrompt\"}", 0);
        release_walk(expect_step(&answer,
                                 "{\"kind\":\"reply\",\"reply\":{\"kind\":\"invalidRequest\",\"status\":400,\"message\":\"this "
                                 "session's models are served by its providers, which take no batch and no other request "
                                 "of this kind, and its prompt is not sent to the upstream: send it to /v1/messages\"}}",
                                 "[]", 0, "another_prompt_is_refused_in_every_session_but_a_bare_one"));
    }
}

/** Routing's own fallback comes first: with a default that runs, a name of the application's own whose provider left goes to it. */
static void a_model_whose_provider_left_falls_to_a_default_that_runs(void) {
    step_result answer = requested_step(
        "{" GAMMA_LEFT(REQUESTED) ",\"default\":[{\"provider\":\"alpha\",\"model\":\"alpha-large\",\"name\":"
                                  "\"Alpha Large\",\"derived\":false}]}",
        BOTH_RUNNING);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}",
        "[]", "[]",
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
    step_result failed = reported_step(walk, "[\"alpha\"]", report);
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

static void a_failures_repeated_headers_are_all_answered(void) {
    expect_failure_headers("{\"kind\":\"failure\",\"status\":503,\"headers\":{\"set-cookie\":\"a=1\",\"x-trace\":\"t\","
                           "\"set-cookie\":\"b=2\",\"retry-after\":\"30\",\"retry-after\":\"60\"},"
                           "\"retryAfterMilliseconds\":5000,\"now\":1000}",
                           503, "{\"set-cookie\":\"a=1\",\"x-trace\":\"t\",\"set-cookie\":\"b=2\",\"retry-after\":\"5\"}",
                           "a_failures_repeated_headers_are_all_answered");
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

#define REFRESH "{\"kind\":\"refreshModels\"}"
#define CALL_BETA "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}"
#define FAILED_WITH_410 "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":410,\"headers\":{}}}"
#define ALPHA_ENTRY(model) "{\"provider\":\"alpha\",\"model\":\"" model "\",\"derived\":false}"
#define BETA_ENTRY "{\"provider\":\"beta\",\"model\":\"beta-large\",\"derived\":false}"
#define GAMMA_ENTRY "{\"provider\":\"gamma\",\"model\":\"gamma-large\",\"derived\":false}"
#define ALPHA_ANSWERED(status) "{\"kind\":\"failure\",\"status\":" #status ",\"headers\":{},\"now\":1000}"

/** Requires alpha's `report` to lead to beta, the user told `notices`. */
static void expect_beta_after(const char *report, const char *status, const char *notices, const char *label) {
    char log[256];
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, report);
    snprintf(log, sizeof log,
             "[{\"level\":\"warn\",\"message\":\"alpha answered %s for alpha-large, so the next chain entry serves " REQUESTED
             "\"}]", status);
    release_walk(expect_noticed_step(&next, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}", log,
                                     notices, 1, label));
    release_walk(walk);
}

/** A provider that is paused, cannot be reached by its vendor or has a refused key leaves the request to the next one. */
static void a_provider_that_cannot_serve_gives_way_to_the_next_entry(void) {
    const char *told = "[{\"kind\":\"key_refused\",\"model\":\"" REQUESTED "\",\"text\":\"forebay: The key for alpha-large was "
                       "refused, so another one answers until you change it.\"}]";
    expect_beta_after(ALPHA_ANSWERED(401), "401", told, "a refused key");
    expect_beta_after(ALPHA_ANSWERED(403), "403", "[]", "a request the vendor refuses this key");
    expect_beta_after(ALPHA_ANSWERED(402), "402", "[]", "a vendor to be paid");
    expect_beta_after(ALPHA_ANSWERED(502), "502", "[]", "a bad gateway");
    expect_beta_after(ALPHA_ANSWERED(503), "503", "[]", "a paused endpoint");
    expect_beta_after(ALPHA_ANSWERED(504), "504", "[]", "a gateway that waited too long");
    expect_beta_after(ALPHA_ANSWERED(529), "529", "[]", "an overloaded vendor");
    expect_beta_after(ALPHA_ANSWERED(410), "410", "[]", "a model the provider no longer offers");
}

/** With nobody behind it a model that went is looked for once among what is offered now, as the user's map heals to it. */
static void a_model_that_went_is_asked_for_once_more(void) {
    const char *label = "a_model_that_went_is_asked_for_once_more";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result went = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, "[]", 1, label);
    release_walk(walk);
    step_result same = reported_step(looking, "[\"alpha\"]", NULL);
    release_walk(expect_step(&same, FAILED_WITH_410, NULL, 0, "what was asked is not asked again"));
    standing_map = "{\"large\":[" ALPHA_ENTRY("alpha-newer") "]}";
    step_result healed = reported_step(looking, "[\"alpha\"]", NULL);
    walk = expect_step(&healed, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-newer\"}", "[]", 1, label);
    release_walk(looking);
    went = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(410));
    release_walk(expect_step(&went, FAILED_WITH_410, "[]", 0, "it is looked for once"));
    release_walk(walk);
}

#define ONLY_ANOTHER "{\"alpha\":{\"models\":{\"my-large\":{}}},\"beta\":{\"models\":{\"beta-large\":{}}}}"
#define TWO_LEFT "{\"alpha\":{\"models\":{\"alpha-large\":{}}},\"beta\":{\"models\":{\"beta-large\":{}}}}"
#define NOT_OFFERED(models, end)                                                                                 \
    "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"" models " chosen for " REQUESTED \
    ", but " end ": choose another model in the interface, which " INTERFACE_COMMAND " opens, then send the prompt again\"" NO_RETRY "}}"
#define ALPHA_IS_GONE NOT_OFFERED("alpha-large is", "alpha does not offer it")

static step_result step_among(const char *map, const char *catalog, const char *request, int refreshed) {
    return first_step_over("{}", map, catalog, BOTH_RUNNING, request, refreshed);
}

/** @implNote The other model of the same provider may be another vendor's, whom the user never chose. */
static void a_chosen_model_that_is_gone_is_an_error_that_names_it(void) {
    static const char *const REQUESTS[] = {"{\"model\":\"" REQUESTED "\"}", "{\"model\":\"" REQUESTED "\",\"operation\":\"countTokens\"}"};
    for (size_t index = 0; index < 2; index++) {
        step_result looks = step_among("{" ALPHA_ALONE "}", ONLY_ANOTHER, REQUESTS[index], 0);
        release_walk(expect_step(&looks, REFRESH, "[]", 0, "a model that is gone is looked for once"));
        step_result gone = step_among("{" ALPHA_ALONE "}", ONLY_ANOTHER, REQUESTS[index], 1);
        release_walk(expect_step(&gone, ALPHA_IS_GONE, NULL, 0, "a model that is gone"));
    }
    step_result off = step_among("{" ALPHA_ALONE "}", ONLY_ANOTHER, PLANNED("{" SWITCHED_OFF("alpha") "}"), 1);
    release_walk(expect_step(&off, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"the provider alpha is "
                             "switched off, so nothing serves " REQUESTED SWITCH_ON("it") "\"" NO_RETRY "}}", NULL, 0, "one of two plugins of a name switched off"));
    const char *two = "{\"large\":[" ALPHA_ENTRY("alpha-large") "," ALPHA_ENTRY("alpha-small") "]}";
    step_result both = step_among(two, ONLY_ANOTHER, REQUESTS[0], 1);
    release_walk(expect_step(&both, NOT_OFFERED("alpha-large, alpha-small are", "alpha does not offer them"), NULL, 0, "two that are gone"));
}

static void the_next_of_the_users_order_answers_for_one_that_is_gone(void) {
    const char *label = "the_next_of_the_users_order_answers_for_one_that_is_gone";
    step_result next = step_among(TWO_ENTRIES, ONLY_ANOTHER, "{\"model\":\"" REQUESTED "\"}", 0);
    forebay_walk *walk = expect_step(&next, CALL_BETA,
                                     "[{\"level\":\"warn\",\"message\":\"alpha does not offer alpha-large, which is chosen for "
                                     REQUESTED "\"}]", 1, label);
    step_result served = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"response\"}");
    release_walk(expect_noticed_step(&served, "{\"kind\":\"done\"}", NULL, FALLBACK_NOTICE, 0, label));
    release_walk(walk);
}

/** The one still asked may go by the same name, so what is chosen waits for it, and is never asked of the other. */
static void a_chosen_model_nobody_lists_yet_waits_for_who_is_still_asked(void) {
    const char *request = "{\"model\":\"" REQUESTED "\"}";
    const char *asking = "{" ALPHA_ALONE "," UNANSWERED_YET("asking") "}";
    step_result waits = step_among(asking, ONLY_ANOTHER, request, 0);
    release_walk(expect_step(&waits, REFRESH, "[]", 0, "while one is asked"));
    step_result later = step_among(asking, ONLY_ANOTHER, request, 1);
    release_walk(expect_step(&later, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"a provider has not "
                             "answered yet which models it serves, so nothing serves " REQUESTED ": try again shortly\"}}", NULL, 0, "still no answer"));
    step_result came = step_among(asking, "{\"alpha\":{\"models\":{\"my-large\":{},\"alpha-large\":{}}}}", request, 1);
    release_walk(expect_step(&came, CALL_ALPHA, "[]", 1, "once it answered"));
    step_result silent = step_among("{" ALPHA_ALONE "," UNANSWERED_YET("silent") "}", ONLY_ANOTHER, request, 1);
    release_walk(expect_step(&silent, ALPHA_IS_GONE, NULL, 0, "one that never answers"));
    const char *behind = "{\"large\":[" ALPHA_ENTRY("alpha-large") "," BETA_ENTRY "]," UNANSWERED_YET("asking") "}";
    step_result first = step_among(behind, ONLY_ANOTHER, request, 0);
    release_walk(expect_step(&first, REFRESH, "[]", 0, "the first of an order waits before the next answers"));
}

/** A provider may answer 410 for a model it took out while the request ran. */
static void a_model_that_goes_during_a_request_leads_to_no_other_of_its_provider(void) {
    const char *label = "a_model_that_goes_during_a_request_leads_to_no_other_of_its_provider";
    step_result begun = step_among("{" ALPHA_ALONE "}", "{\"alpha\":{\"models\":{\"alpha-large\":{},\"my-large\":{}}}}",
                                   "{\"model\":\"" REQUESTED "\"}", 0);
    forebay_walk *walk = expect_step(&begun, CALL_ALPHA, "[]", 1, label);
    step_result went = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, "[]", 1, label);
    standing_catalog = ONLY_ANOTHER;
    step_result gone = reported_step(looking, "[\"alpha\"]", NULL);
    release_walk(expect_step(&gone, ALPHA_IS_GONE, NULL, 0, label));
    release_walk(looking);
    release_walk(walk);
}

/** A vendor may have done the work of a call that ended in a 504, which a second one would pay for twice. */
static void no_target_is_asked_twice_for_one_request(void) {
    const char *label = "no_target_is_asked_twice_for_one_request";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, ALPHA_ANSWERED(504));
    forebay_walk *second = expect_step(&next, CALL_BETA, NULL, 1, label);
    step_result went = reported_step(second, BOTH_RUNNING, ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, NULL, 1, label);
    step_result again = reported_step(looking, BOTH_RUNNING, NULL);
    release_walk(expect_step(&again, FAILED_WITH_410, NULL, 0, label));
    standing_map = "{\"large\":[" ALPHA_ENTRY("alpha-large") "," ALPHA_ENTRY("alpha-newer") "]}";
    step_result added = reported_step(looking, BOTH_RUNNING, NULL);
    release_walk(expect_step(&added, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-newer\"}", NULL, 1, "one that came new"));
    release_walk(looking);
    release_walk(second);
    release_walk(walk);
}

/** What the user takes out of the map while a target is asked gets nothing any more, and what they put in may be asked. */
static void a_request_that_runs_follows_the_map(void) {
    forebay_walk *walk = walk_calling_alpha("a request that runs");
    standing_map = "{\"large\":[" ALPHA_ENTRY("alpha-large") "]}";
    step_result alone = reported_step(walk, BOTH_RUNNING, ALPHA_ANSWERED(503));
    release_walk(expect_step(&alone, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":503,\"headers\":{}}}",
                             NULL, 0, "the next target taken out"));
    standing_map = "{\"large\":[" GAMMA_ENTRY "," BETA_ENTRY "]}";
    step_result added = reported_step(walk, "[\"alpha\",\"beta\",\"gamma\"]", "{\"kind\":\"thrown\",\"message\":\"refused\"}");
    release_walk(expect_step(&added, "{\"kind\":\"callProvider\",\"provider\":\"gamma\",\"model\":\"gamma-large\"}", NULL, 1,
                             "another put before it"));
    standing_map = "{\"large\":[]}";
    step_result none = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"thrown\",\"message\":\"refused\"}");
    release_walk(expect_step(&none, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"proxyError\",\"status\":502,\"message\":"
                             "\"no chain entry could serve the request: refused\"}}", NULL, 0, "none left"));
    step_result served = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"streamed\"}");
    release_walk(expect_step(&served, "{\"kind\":\"done\"}", "[]", 0, "an answer that came counts whatever the map says"));
    release_walk(walk);
}

/** Two plugins of one name, or one switched off meanwhile: the host asks neither, and says so where nobody is left. */
static void a_target_the_host_does_not_ask_is_passed_over(void) {
    const char *label = "a_target_the_host_does_not_ask_is_passed_over";
    const char *unasked = "{\"kind\":\"unasked\",\"message\":\"the provider alpha was switched off\"}";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result next = reported_step(walk, BOTH_RUNNING, unasked);
    release_walk(expect_step(&next, CALL_BETA,
                             "[{\"level\":\"warn\",\"message\":\"alpha was not asked for alpha-large, so the next chain entry serves "
                             REQUESTED ": the provider alpha was switched off\"}]", 1, label));
    step_result alone = reported_step(walk, "[\"alpha\"]", unasked);
    release_walk(expect_step(&alone, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"the provider alpha was "
                             "switched off, so nothing serves " REQUESTED ": choose another model in the interface, which "
                             INTERFACE_COMMAND " opens, then send the prompt again\"" NO_RETRY "}}", NULL, 0, label));
    step_result failed = reported_step(walk, BOTH_RUNNING, ALPHA_ANSWERED(503));
    forebay_walk *second = expect_step(&failed, CALL_BETA, NULL, 1, label);
    step_result off = reported_step(second, BOTH_RUNNING, "{\"kind\":\"unasked\",\"message\":\"the provider beta was switched off\"}");
    release_walk(expect_step(&off, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"proxyError\",\"status\":502,\"message\":\"no chain entry could "
                             "serve the request: alpha answered 503; the provider beta was switched off\"}}", NULL, 0, "a failure before it comes first"));
    release_walk(second);
    step_result absent = reported_step(walk, "[\"alpha\"]", "{\"kind\":\"thrown\",\"message\":\"it could not be reached\"}");
    release_walk(expect_step(&absent, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"proxyError\",\"status\":502,\"message\":\"no chain entry could "
                             "serve the request: it could not be reached; no running plugin provides beta, which routing chose to serve beta-large\"}}",
                             NULL, 0, "a failure before one that does not run comes first"));
    release_walk(walk);
}

/** A map changed a moment ago may name a model its provider has not listed so far. */
static void a_request_waits_once_for_what_a_changed_map_names(void) {
    const char *label = "a_request_waits_once_for_what_a_changed_map_names";
    const char *map = "{\"large\":[" ALPHA_ENTRY("alpha-large") "],\"$routing.ahead\":[]}";
    step_result waits = first_step("{}", map, BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 0);
    release_walk(expect_step(&waits, REFRESH, "[]", 0, label));
    step_result goes = first_step("{}", map, BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_step(&goes, CALL_ALPHA, "[]", 1, label));
}

static void expect_alphas_own_answer(const char *running, const char *report, const char *status, const char *label) {
    char reply[256];
    forebay_walk *walk = walk_calling_alpha(label);
    step_result failed = reported_step(walk, running, report);
    snprintf(reply, sizeof reply, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":%s,\"headers\":{}}}", status);
    release_walk(expect_step(&failed, reply, "[]", 0, label));
    release_walk(walk);
}

/** What the request itself is at fault for stays the client's, as does any failure that nobody is left to stand in for. */
static void a_failure_nobody_can_stand_in_for_is_the_clients(void) {
    expect_alphas_own_answer(BOTH_RUNNING, ALPHA_ANSWERED(400), "400", "a request the vendor refuses");
    expect_alphas_own_answer(BOTH_RUNNING, ALPHA_ANSWERED(404), "404", "a model the vendor lacks");
    expect_alphas_own_answer(BOTH_RUNNING, ALPHA_ANSWERED(500), "500", "a vendor's fault");
    expect_alphas_own_answer("[\"alpha\"]", ALPHA_ANSWERED(503), "503", "a pause and nobody left");
}

/** @implNote Handed the 401 itself, Claude Code takes the user's own login for refused, renews it and asks to sign in again. */
static void a_refused_key_nobody_stands_in_for_is_told_as_the_providers(void) {
    const char *label = "a_refused_key_nobody_stands_in_for_is_told_as_the_providers";
    forebay_walk *walk = walk_calling_alpha(label);
    step_result failed = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(401));
    release_walk(expect_step(&failed,
                             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"alpha answered 401 for "
                             "alpha-large, so its key is refused and nothing serves " REQUESTED ": set a new key in the interface, which "
                             INTERFACE_COMMAND " opens, then send the prompt again\"" NO_RETRY "}}",
                             "[{\"level\":\"warn\",\"message\":\"alpha answered 401 for alpha-large, and nobody is left to serve " REQUESTED
                             "\"}]", 0, label));
    release_walk(walk);
}

#define REFUSED_WITH(body) "{\"kind\":\"failure\",\"status\":403,\"headers\":{},\"now\":1000,\"message\":\"" body "\"}"

/** Expects alpha's 403, whose `body` stands in a JSON text, to end the request saying `reason`, and the log to keep it out. */
static void expect_refused_request(const char *report, const char *reason, const char *label) {
    char reply[1024];
    forebay_walk *walk = walk_calling_alpha(label);
    step_result failed = reported_step(walk, "[\"alpha\"]", report);
    snprintf(reply, sizeof reply,
             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"alpha refused the request for "
             "alpha-large with 403 and nothing else serves " REQUESTED ": map the model to another target in the interface, which "
             INTERFACE_COMMAND " opens, then send the prompt again%s\"" NO_RETRY "}}", reason);
    release_walk(expect_step(&failed, reply,
                             "[{\"level\":\"warn\",\"message\":\"alpha answered 403 for alpha-large, and nobody is left to serve " REQUESTED
                             "\"}]", 0, label));
    release_walk(walk);
}

/** A 403 is as often a model, a region or a text the account may not have, so it is the vendor's to say what it refused. */
static void a_refused_request_is_told_in_the_vendors_words(void) {
    expect_refused_request(ALPHA_ANSWERED(403), "", "no body");
    expect_refused_request(REFUSED_WITH("{\\\"error\\\":{\\\"type\\\":\\\"permission_error\\\",\\\"message\\\":\\\"not in your region\\\"}}"),
                           ". It said: not in your region", "an error's message");
    expect_refused_request(REFUSED_WITH("[{\\\"error\\\":{\\\"code\\\":403,\\\"message\\\":\\\"a\\\\nb\\\"}}]"), ". It said: a b",
                           "a list, and a line break");
    expect_refused_request(REFUSED_WITH("{\\\"error\\\":\\\"not yours\\\"}"), ". It said: not yours", "an error that is a text");
    expect_refused_request(REFUSED_WITH("{\\\"message\\\":\\\"no\\\"}"), ". It said: no", "a message alone");
    expect_refused_request(REFUSED_WITH("<html>403</html>"), "", "a page");
    expect_refused_request(REFUSED_WITH("{\\\"error\\\":{\\\"message\\\":\\\" \\\"}}"), "", "a blank message");
}

/** A vendor may send a page of text, of which a terminal shows a line or two. */
static void a_long_reason_is_cut_between_two_characters(void) {
    char body[2048] = "{\"kind\":\"failure\",\"status\":403,\"headers\":{},\"now\":1000,\"message\":\"{\\\"message\\\":\\\"";
    char told[512] = ". It said: ";
    for (int index = 0; index < 400; index++) {
        strcat(body, "\xc3\xa9");
    }
    strcat(body, "\\\"}\"}");
    for (int index = 0; index < 150; index++) {
        strcat(told, "\xc3\xa9");
    }
    strcat(told, "...");
    expect_refused_request(body, told, "a long reason");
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

static void a_limits_repeated_headers_are_all_answered(void) {
    const char *label = "a_limits_repeated_headers_are_all_answered";
    forebay_walk *walk = walk_after_alpha_limited("{\"kind\":\"failure\",\"status\":429,\"headers\":{\"set-cookie\":\"a=1\","
                                                  "\"retry-after\":\"30\",\"set-cookie\":\"b=2\"},\"now\":1000}",
                                                  label);
    expect_exhausted_reply(walk, "{\"kind\":\"thrown\",\"message\":\"bust\"}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"set-cookie\":\"a=1\","
                           "\"retry-after\":\"30\",\"set-cookie\":\"b=2\"},\"resetAt\":31000}}",
                           "[{\"level\":\"warn\",\"message\":\"beta failed beta-large, and no chain entry is left to "
                           "serve " REQUESTED ": bust\"}]",
                           label);
}

static void the_reset_of_who_answers_again_first_is_kept(void) {
    const char *label = "the_reset_of_who_answers_again_first_is_kept";
    const char *first = "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"30\",\"x-first\":\"1\"},"
                        "\"now\":1000}";
    const char *exhausted_log = "[{\"level\":\"warn\",\"message\":\"beta-large is rate limited, and no chain entry is "
                                "left to serve " REQUESTED "\"}]";
    expect_exhausted_reply(walk_after_alpha_limited(first, label),
                           "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"x-second\":\"2\"},\"now\":2000}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":\"30\",\"x-first\":\"1\"},"
                           "\"resetAt\":31000}}",
                           exhausted_log, label);
    expect_exhausted_reply(walk_after_alpha_limited(first, label),
                           "{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"15\"},\"now\":2000}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":"
                           "\"15\"},\"resetAt\":17000}}",
                           exhausted_log, label);
}

static void milliseconds_win_over_retry_after_in_a_report(void) {
    const char *label = "milliseconds_win_over_retry_after_in_a_report";
    forebay_walk *walk =
        walk_after_alpha_limited("{\"kind\":\"failure\",\"status\":429,\"headers\":{\"retry-after\":\"30\"},"
                                 "\"retryAfterMilliseconds\":5500,\"now\":1000}",
                                 label);
    expect_exhausted_reply(walk, "{\"kind\":\"thrown\",\"message\":\"bust\"}",
                           "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{\"retry-after\":"
                           "\"30\"},\"resetAt\":6500}}",
                           "[{\"level\":\"warn\",\"message\":\"beta failed beta-large, and no chain entry is left to "
                           "serve " REQUESTED ": bust\"}]",
                           label);
}

#define ON_ACCOUNT(id, status) \
    "{\"kind\":\"failure\",\"now\":1000,\"status\":" #status ",\"headers\":{},\"account\":\"" id "\"}"
#define LIMITED_ON(id, seconds) \
    "{\"kind\":\"failure\",\"now\":1000,\"status\":429,\"headers\":{\"retry-after\":\"" seconds "\"},\"account\":\"" id "\"}"
#define FREE(id) "{\"id\":\"" id "\",\"available\":true}"
#define LIMITED_UNTIL(id, at) "{\"id\":\"" id "\",\"availableAt\":" at "}"
#define WAITS_FOR_THE_USER(id) "{\"id\":\"" id "\"}"
#define ACCOUNTS(listed) "{\"kind\":\"accounts\",\"accounts\":[" listed "]}"
#define ALPHA_ALONE_RUNS "[\"alpha\"]"
#define LIST_ALPHA "{\"kind\":\"listAccounts\",\"provider\":\"alpha\",\"model\":\"alpha-large\"}"
#define ALPHA_ON(id) "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-large\",\"account\":\"" id "\"}"
#define BETA_CALLED "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\"}"
#define MOVED(from, status, to)                                                                                   \
    "[{\"level\":\"warn\",\"message\":\"alpha's account " from " answered " status " for alpha-large, so its account " \
    to " is asked\"}]"
#define LIMITED_REPLY(headers, at) \
    "{\"kind\":\"reply\",\"reply\":{\"kind\":\"rateLimited\",\"headers\":{" headers "},\"resetAt\":" at "}}"

/** Reports to the walk, releases it and answers the walk of the step that has to follow; `log` NULL for one not looked at. */
static forebay_walk *followed(forebay_walk *walk, const char *running, const char *report, const char *step, const char *log,
                              int expects_walk, const char *label) {
    step_result next = reported_step(walk, running, report);
    forebay_walk *after = expect_step(&next, step, log, expects_walk, label);
    release_walk(walk);
    return after;
}

/** The walk that asked alpha for its accounts once its own pick, account a, failed with `report`. */
static forebay_walk *walk_listing_alpha(const char *running, const char *report, const char *label) {
    return followed(walk_calling_alpha(label), running, report, LIST_ALPHA, "[]", 1, label);
}

static void a_limited_account_hands_the_request_to_the_next_one(void) {
    const char *label = "a_limited_account_hands_the_request_to_the_next_one";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), label);
    walk = followed(walk, BOTH_RUNNING, ACCOUNTS(LIMITED_UNTIL("a", "61000") "," FREE("b")), ALPHA_ON("b"), MOVED("a", "429", "b"), 1,
                    label);
    release_walk(followed(walk, BOTH_RUNNING, "{\"kind\":\"streamed\",\"account\":\"b\"}", "{\"kind\":\"done\"}",
                          "[{\"level\":\"info\",\"message\":\"alpha served " REQUESTED " on its account b\"}]", 0, label));
    release_walk(followed(walk_calling_alpha(label), BOTH_RUNNING, "{\"kind\":\"response\",\"account\":\"a\"}", "{\"kind\":\"done\"}",
                          "[{\"level\":\"info\",\"message\":\"alpha served " REQUESTED " on its account a\"}]", 0, "its own pick"));
}

static void every_fault_of_an_account_moves_on_and_no_other_does(void) {
    static const char *const FAULTS[] = {ON_ACCOUNT("a", 401), ON_ACCOUNT("a", 402), ON_ACCOUNT("a", 403), ON_ACCOUNT("a", 429)};
    static const char *const OTHERS[] = {ON_ACCOUNT("a", 502), ON_ACCOUNT("a", 503), ON_ACCOUNT("a", 529), ON_ACCOUNT("a", 410),
                                         "{\"kind\":\"thrown\",\"message\":\"reset\",\"account\":\"a\"}",
                                         "{\"kind\":\"streamFailed\",\"message\":\"reset\",\"account\":\"a\"}"};
    for (size_t index = 0; index < sizeof FAULTS / sizeof FAULTS[0]; index++) {
        release_walk(walk_listing_alpha(BOTH_RUNNING, FAULTS[index], FAULTS[index]));
    }
    for (size_t index = 0; index < sizeof OTHERS / sizeof OTHERS[0]; index++) {
        release_walk(followed(walk_calling_alpha(OTHERS[index]), BOTH_RUNNING, OTHERS[index], BETA_CALLED, NULL, 1, OTHERS[index]));
    }
    expect_alphas_own_answer(BOTH_RUNNING, ON_ACCOUNT("a", 400), "400", "a request at fault on an account");
}

/** The accounts go in the order they came in, one that is listed twice or that failed first is not asked again. */
#define KEY_TOLD(account)                                                                                            \
    "[{\"kind\":\"key_refused\",\"model\":\"" REQUESTED "\",\"text\":\"forebay: The key for alpha-large (account " account  \
    ") was refused, so another one answers until you change it.\"}]"

/** followed for a step that tells the user of the refused key of `account`. */
static forebay_walk *followed_telling(forebay_walk *walk, const char *running, const char *report, const char *step, const char *log,
                                      const char *told, const char *label) {
    step_result next = reported_step(walk, running, report);
    forebay_walk *after = expect_noticed_step(&next, step, log, told, 1, label);
    release_walk(walk);
    return after;
}

static void each_account_is_asked_once_and_then_the_next_entry(void) {
    const char *label = "each_account_is_asked_once_and_then_the_next_entry";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("b", "60"), label);
    walk = followed(walk, BOTH_RUNNING,
                    ACCOUNTS(FREE("a") "," FREE("b") "," WAITS_FOR_THE_USER("d") "," FREE("a") "," FREE("c")), ALPHA_ON("a"),
                    MOVED("b", "429", "a"), 1, label);
    walk = followed_telling(walk, BOTH_RUNNING, ON_ACCOUNT("a", 401), ALPHA_ON("c"), MOVED("a", "401", "c"), KEY_TOLD("a"), label);
    release_walk(followed(walk, BOTH_RUNNING, LIMITED_ON("c", "30"), BETA_CALLED,
                          "[{\"level\":\"warn\",\"message\":\"alpha-large is rate limited, so the next chain entry serves " REQUESTED
                          "\"}]", 1, label));
}

static void expect_limited_at_the_end(forebay_walk *walk, const char *report, const char *reply, const char *label) {
    step_result ended = reported_step(walk, ALPHA_ALONE_RUNS, report);
    release_walk(expect_noticed_step(&ended, reply, NULL, NULL, 0, label));
    release_walk(walk);
}

/** The first to end counts, an account's that was not asked too, and a refused key among them does not hide the limit. */
static void limited_accounts_end_with_the_limit_that_ends_first(void) {
    const char *label = "limited_accounts_end_with_the_limit_that_ends_first";
    forebay_walk *walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "60"), label);
    walk = followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, label);
    expect_limited_at_the_end(walk, LIMITED_ON("b", "30"), LIMITED_REPLY("\"retry-after\":\"30\"", "31000"), "the second ends first");
    walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "60"), label);
    expect_limited_at_the_end(walk, ACCOUNTS(LIMITED_UNTIL("a", "61000") "," LIMITED_UNTIL("b", "21000")), LIMITED_REPLY("", "21000"),
                              "one that was not asked ends first");
    walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "60"), label);
    walk = followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, label);
    expect_limited_at_the_end(walk, ON_ACCOUNT("b", 401), LIMITED_REPLY("\"retry-after\":\"60\"", "61000"), "a refused key at last");
    walk = walk_listing_alpha(ALPHA_ALONE_RUNS, ON_ACCOUNT("a", 401), label);
    expect_limited_at_the_end(walk, ACCOUNTS(LIMITED_UNTIL("b", "21000")), LIMITED_REPLY("", "21000"), "a limit behind a refused key");
}

#define FELL_AT_401 \
    "[{\"level\":\"warn\",\"message\":\"alpha answered 401 for alpha-large, so the next chain entry serves " REQUESTED "\"}]"

/** Whoever answers in its place, since nothing else tells the user that a key they gave is refused. */
static void a_refused_key_is_told_naming_its_account(void) {
    const char *label = "a_refused_key_is_told_naming_its_account";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, ON_ACCOUNT("a", 401), label);
    walk = followed_telling(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), ALPHA_ON("b"), MOVED("a", "401", "b"), KEY_TOLD("a"), label);
    release_walk(followed_telling(walk, BOTH_RUNNING, ON_ACCOUNT("b", 401), BETA_CALLED, FELL_AT_401, KEY_TOLD("b"), label));
    walk = walk_listing_alpha(BOTH_RUNNING, ON_ACCOUNT("a", 401), label);
    release_walk(followed_telling(walk, BOTH_RUNNING, ACCOUNTS(WAITS_FOR_THE_USER("a")), BETA_CALLED, FELL_AT_401, KEY_TOLD("a"),
                                  "one account alone"));
    walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), label);
    walk = followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, label);
    release_walk(followed_telling(walk, BOTH_RUNNING, ON_ACCOUNT("b", 401), BETA_CALLED,
                                  "[{\"level\":\"warn\",\"message\":\"alpha's account b answered 401 for alpha-large\"},"
                                  "{\"level\":\"warn\",\"message\":\"alpha-large is rate limited, so the next chain entry serves " REQUESTED
                                  "\"}]", KEY_TOLD("b"), "behind a limit"));
}

/** Another account may answer again in a moment, so the limit of hours is not what stopped the request. */
static void a_moments_failure_is_not_told_as_the_limit_of_another_account(void) {
    static const char *const OWN = "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":%d,\"headers\":{}}}";
    static const char *const REPORTS[] = {ON_ACCOUNT("b", 502), ON_ACCOUNT("b", 503), ON_ACCOUNT("b", 529)};
    static const int STATUSES[] = {502, 503, 529};
    for (size_t index = 0; index < 3; index++) {
        char reply[256];
        forebay_walk *walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "18000"), REPORTS[index]);
        walk = followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, REPORTS[index]);
        snprintf(reply, sizeof reply, OWN, STATUSES[index]);
        release_walk(followed(walk, ALPHA_ALONE_RUNS, REPORTS[index], reply, "[]", 0, REPORTS[index]));
    }
    forebay_walk *walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "18000"), "a model that went");
    walk = followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, "a model that went");
    release_walk(followed(walk, ALPHA_ALONE_RUNS, ON_ACCOUNT("b", 410), "{\"kind\":\"refreshModels\"}", "[]", 1, "a model that went"));
    walk = walk_listing_alpha(ALPHA_ALONE_RUNS, LIMITED_ON("a", "18000"), "a reset connection");
    walk = followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, "a reset connection");
    release_walk(followed(walk, ALPHA_ALONE_RUNS, "{\"kind\":\"thrown\",\"message\":\"reset\",\"account\":\"b\"}",
                          "{\"kind\":\"reply\",\"reply\":{\"kind\":\"proxyError\",\"status\":502,\"message\":\"no chain entry could serve "
                          "the request: reset; no running plugin provides beta, which routing chose to serve beta-large\"}}", NULL, 0, "a reset connection"));
}

#define WAIT_FOR(milliseconds) "{\"kind\":\"wait\",\"wait\":" milliseconds "}"
#define WAITED "{\"kind\":\"waited\"}"

/** Another account has the whole conversation to read anew, which costs more than a moment. */
static void a_limit_of_a_moment_is_waited_out_once_on_the_same_account(void) {
    const char *label = "a_limit_of_a_moment_is_waited_out_once_on_the_same_account";
    forebay_walk *walk = followed(walk_calling_alpha(label), BOTH_RUNNING, LIMITED_ON("a", "5"), WAIT_FOR("5000"),
                                  "[{\"level\":\"info\",\"message\":\"alpha limits alpha-large for 5000 ms, which is waited out\"}]",
                                  1, label);
    walk = followed(walk, BOTH_RUNNING, WAITED, ALPHA_ON("a"), "[]", 1, "the same account");
    walk = followed(walk, BOTH_RUNNING, LIMITED_ON("a", "2"), LIST_ALPHA, "[]", 1, "limited again");
    walk = followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), ALPHA_ON("b"), MOVED("a", "429", "b"), 1, "the next one");
    release_walk(followed(walk, BOTH_RUNNING, LIMITED_ON("b", "3"), BETA_CALLED, NULL, 1, "one wait a request"));
    release_walk(followed(walk_calling_alpha(label), BOTH_RUNNING, LIMITED_ON("a", "6"), LIST_ALPHA, "[]", 1, "a longer one"));
    release_walk(followed(walk_calling_alpha(label), BOTH_RUNNING, "{\"kind\":\"failure\",\"now\":1000,\"status\":429,\"headers\":{\"retry-after\":\"4\"}}",
                          WAIT_FOR("4000"), NULL, 1, "no account named"));
    walk = followed(walk_calling_alpha(label), ALPHA_ALONE_RUNS, LIMITED_ON("a", "4"), WAIT_FOR("4000"), NULL, 1, "a model that went after");
    walk = followed(walk, ALPHA_ALONE_RUNS, WAITED, ALPHA_ON("a"), "[]", 1, "a model that went after");
    walk = followed(walk, ALPHA_ALONE_RUNS, ON_ACCOUNT("a", 410), "{\"kind\":\"refreshModels\"}", "[]", 1, "a model that went after");
    standing_map = "{\"large\":[" ALPHA_ENTRY("alpha-newer") "]}";
    step_result healed = reported_step(walk, ALPHA_ALONE_RUNS, NULL);
    forebay_walk *newer = expect_step(&healed, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-newer\"}", NULL, 1, label);
    release_walk(walk);
    release_walk(followed(newer, ALPHA_ALONE_RUNS, LIMITED_ON("a", "2"),
                          "{\"kind\":\"listAccounts\",\"provider\":\"alpha\",\"model\":\"alpha-newer\"}", "[]", 1, "one wait over a refresh"));
}

/**
 * A provider refuses an account from its own notes without naming it, once another request met the limit, or when the account
 * was removed: the walk knows which it asked for.
 */
static void an_account_that_was_waited_for_is_known_without_being_named(void) {
    static const char *const UNNAMED[] = {"{\"kind\":\"failure\",\"now\":1000,\"status\":429,\"headers\":{\"retry-after\":\"20\"}}", ALPHA_ANSWERED(401)};
    static const char *const MOVES[] = {MOVED("a", "429", "b"), MOVED("a", "401", "b")};
    for (size_t index = 0; index < 2; index++) {
        const char *label = UNNAMED[index];
        forebay_walk *walk = followed(walk_calling_alpha(label), BOTH_RUNNING, LIMITED_ON("a", "5"), WAIT_FOR("5000"), NULL, 1, label);
        walk = followed(walk, BOTH_RUNNING, WAITED, ALPHA_ON("a"), "[]", 1, label);
        walk = followed(walk, BOTH_RUNNING, UNNAMED[index], LIST_ALPHA, "[]", 1, label);
        step_result next = reported_step(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")));
        release_walk(expect_noticed_step(&next, ALPHA_ON("b"), MOVES[index], "[]", 1, label));
        release_walk(walk);
    }
    for (int is_alone = 0; is_alone < 2; is_alone++) {
        const char *label = is_alone ? "a removed account, nobody left" : "a removed account, the next model";
        const char *running = is_alone ? ALPHA_ALONE_RUNS : BOTH_RUNNING;
        forebay_walk *walk = followed(walk_calling_alpha(label), running, LIMITED_ON("a", "5"), WAIT_FOR("5000"), NULL, 1, label);
        walk = followed(walk, running, WAITED, ALPHA_ON("a"), "[]", 1, label);
        walk = followed(walk, running, UNNAMED[1], LIST_ALPHA, "[]", 1, label);
        step_result last = reported_step(walk, running, ACCOUNTS(""));
        release_walk(expect_noticed_step(&last, is_alone ? "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"alpha answered 401 "
                                                   "for alpha-large, as its account a cannot be used, and nothing serves " REQUESTED ": check its "
                                                   "accounts in the interface, which " INTERFACE_COMMAND " opens, then send the prompt again\"" NO_RETRY "}}"
                                                 : BETA_CALLED,
                                         is_alone ? NULL : "[{\"level\":\"warn\",\"message\":\"alpha answered 401 for alpha-large, so the next chain "
                                                           "entry serves " REQUESTED "\"}]", "[]", is_alone ? 0 : 1, label));
        release_walk(walk);
    }
    const char *behind = "a removed account behind a limited one";
    forebay_walk *walk = followed(walk_calling_alpha(behind), BOTH_RUNNING, LIMITED_ON("a", "5"), WAIT_FOR("5000"), NULL, 1, behind);
    walk = followed(walk, BOTH_RUNNING, WAITED, ALPHA_ON("a"), "[]", 1, behind);
    walk = followed(walk, BOTH_RUNNING, UNNAMED[1], LIST_ALPHA, "[]", 1, behind);
    release_walk(followed(walk, BOTH_RUNNING, ACCOUNTS(LIMITED_UNTIL("b", "61000")), BETA_CALLED,
                          "[{\"level\":\"warn\",\"message\":\"alpha's account a answered 401 for alpha-large\"},"
                          "{\"level\":\"warn\",\"message\":\"alpha-large is rate limited, so the next chain entry serves " REQUESTED "\"}]", 1, behind));
    release_walk(followed(walk_calling_alpha("an account never named"), BOTH_RUNNING, ALPHA_ANSWERED(401), BETA_CALLED, NULL, 1, "an account never named"));
}

/** What the user takes out of the map while it is asked gets nothing any more, on none of its accounts. */
static void a_target_taken_out_is_asked_on_no_other_account(void) {
    const char *label = "a_target_taken_out_is_asked_on_no_other_account";
    static const char *const WITHOUT_ALPHA = "{\"large\":[" BETA_ENTRY "]}";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), label);
    standing_map = WITHOUT_ALPHA;
    release_walk(followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), BETA_CALLED, NULL, 1, label));
    walk = walk_calling_alpha(label);
    standing_map = WITHOUT_ALPHA;
    release_walk(followed(walk, BOTH_RUNNING, LIMITED_ON("a", "60"), BETA_CALLED, NULL, 1, "before its accounts are listed"));
    walk = walk_calling_alpha(label);
    standing_map = WITHOUT_ALPHA;
    release_walk(followed(walk, BOTH_RUNNING, LIMITED_ON("a", "2"), BETA_CALLED, NULL, 1, "nor waited for"));
    walk = followed(walk_calling_alpha(label), BOTH_RUNNING, LIMITED_ON("a", "2"), WAIT_FOR("2000"), NULL, 1, label);
    standing_map = WITHOUT_ALPHA;
    release_walk(followed(walk, BOTH_RUNNING, WAITED, BETA_CALLED, NULL, 1, "taken out while it was waited for"));
    walk = followed(walk_calling_alpha(label), BOTH_RUNNING, LIMITED_ON("a", "2"), WAIT_FOR("2000"), NULL, 1, label);
    release_walk(followed(walk, "[\"beta\"]", WAITED, BETA_CALLED, NULL, 1, "switched off while it was waited for"));
}

#define ALPHA_ON_MY_LARGE(id) "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"my-large\",\"account\":\"" id "\"}"

/** The provider asked goes on with the request it was given, on its other accounts too. */
static void a_second_provider_that_comes_meanwhile_takes_no_request_away(void) {
    const char *label = "a_second_provider_that_comes_meanwhile_takes_no_request_away";
    step_result begun = step_among("{}", "{\"alpha\":{\"models\":{\"my-large\":{}}}}", "{\"model\":\"my-large\"}", 0);
    forebay_walk *walk = expect_step(&begun, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"my-large\"}", "[]", 1, label);
    walk = followed(walk, BOTH_RUNNING, LIMITED_ON("a", "60"), "{\"kind\":\"listAccounts\",\"provider\":\"alpha\",\"model\":\"my-large\"}",
                    NULL, 1, label);
    standing_catalog = BOTH_OFFER;
    release_walk(followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), ALPHA_ON_MY_LARGE("b"), NULL, 1, label));
}

/** What the vendor said on the last account asked is the client's, as it is with one account. */
static void a_failure_of_the_last_account_is_the_clients(void) {
    const char *label = "a_failure_of_the_last_account_is_the_clients";
    const char *reply = "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":402,\"headers\":{}}}";
    forebay_walk *walk = walk_listing_alpha(ALPHA_ALONE_RUNS, ON_ACCOUNT("a", 402), label);
    release_walk(followed(walk, ALPHA_ALONE_RUNS, ACCOUNTS(""), reply, "[]", 0, label));
}

/** A request at fault ends with the vendor's own words, whatever limit another account has. */
static void a_request_at_fault_is_the_clients_behind_a_limit_too(void) {
    const char *label = "a_request_at_fault_is_the_clients_behind_a_limit_too";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), label);
    walk = followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")), ALPHA_ON("b"), NULL, 1, label);
    release_walk(followed(walk, BOTH_RUNNING, ON_ACCOUNT("b", 400),
                          "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":400,\"headers\":{}}}", "[]", 0, label));
}

/** Another provider's accounts are its own: the next entry is asked for them anew. */
static void the_next_entry_has_accounts_of_its_own(void) {
    const char *label = "the_next_entry_has_accounts_of_its_own";
    forebay_walk *walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), label);
    walk = followed(walk, BOTH_RUNNING, ACCOUNTS(""), BETA_CALLED, NULL, 1, label);
    walk = followed(walk, BOTH_RUNNING, ON_ACCOUNT("a", 403),
                    "{\"kind\":\"listAccounts\",\"provider\":\"beta\",\"model\":\"beta-large\"}", "[]", 1, label);
    release_walk(followed(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")),
                          "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"beta-large\",\"account\":\"b\"}", NULL, 1, label));
}

static void accounts_are_reported_only_when_they_were_asked_for(void) {
    forebay_walk *walk = walk_calling_alpha("accounts nobody asked for");
    step_result refused = reported_step(walk, BOTH_RUNNING, ACCOUNTS(FREE("b")));
    expect_malformed(&refused, "accounts nobody asked for");
    release_walk(walk);
    walk = walk_listing_alpha(BOTH_RUNNING, LIMITED_ON("a", "60"), "a failure in place of the accounts");
    refused = reported_step(walk, BOTH_RUNNING, LIMITED_ON("a", "60"));
    expect_malformed(&refused, "a failure in place of the accounts");
    refused = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"accounts\",\"accounts\":[{\"available\":true}]}");
    expect_malformed(&refused, "an account without an id");
    release_walk(walk);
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
    expect_unserved(&answer, "",
                    "the providers alpha, beta are not running, so nothing serves " REQUESTED
                    MAP_AGAIN("one of them"),
                    "a_chain_of_missing_providers_never_calls_one");
}

static void an_empty_chain_asks_for_a_refresh_once(void) {
    const char *label = "an_empty_chain_asks_for_a_refresh_once";
    step_result first = requested_step("{}", BOTH_RUNNING);
    release_walk(expect_step(&first, REFRESH, "[]", 0, label));
    step_result refreshed = first_step("{}", "{}", BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_step(&refreshed,
                             "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\""
                             NOTHING_CHOSEN_FOR(REQUESTED) "\"" NO_RETRY "}}", "[]", 0, label));
}

/** A model the user picked where the models are listed is a choice like one in the map. */
static void a_picked_model_is_replaced_by_nothing_but_what_stands_behind_it(void) {
    static const char OFFERED[] = "{\"alpha\":{\"models\":{\"alpha-large\":{},\"my-large\":{}}},\"beta\":{\"models\":{\"beta-large\":{}}}}";
    static const char CHOSEN[] = "{\"large\":[" ALPHA_ENTRY("alpha-large") "," BETA_ENTRY "],\"default\":[" BETA_ENTRY "]}";
    const char *picked = "{\"model\":\"my-large\"}";
    step_result begun = step_among(CHOSEN, OFFERED, picked, 0);
    forebay_walk *walk = expect_step(&begun, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"my-large\"}", "[]", 1, "a picked model");
    step_result failed = reported_step(walk, BOTH_RUNNING, ALPHA_ANSWERED(503));
    release_walk(expect_step(&failed, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"providerFailure\",\"status\":503,\"headers\":{}}}", "[]", 0,
                             "one that fails"));
    step_result went = reported_step(walk, BOTH_RUNNING, ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, "[]", 1, "one that went");
    standing_catalog = TWO_LEFT;
    step_result gone = reported_step(looking, BOTH_RUNNING, NULL);
    release_walk(expect_step(&gone, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"my-large is chosen, but alpha "
                             "does not offer it: " PICK_ANOTHER ", then send the prompt again\"" NO_RETRY "}}", NULL, 0, "one that went"));
    pick_model = "/pick";
    step_result again = reported_step(looking, BOTH_RUNNING, NULL);
    pick_model = NULL;
    release_walk(expect_step(&again, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"my-large is chosen, but alpha "
                             "does not offer it: pick another model with /pick, then send the prompt again\"" NO_RETRY "}}", NULL, 0,
                             "the application's command"));
    release_walk(looking);
    release_walk(walk);
    for (int is_refreshed = 0; is_refreshed < 2; is_refreshed++) {
        step_result absent = step_among(CHOSEN, TWO_LEFT, picked, is_refreshed);
        release_walk(expect_step(&absent, is_refreshed ? "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\""
                                                         NOBODY_OFFERS("my-large") "\"" NO_RETRY "}}" : REFRESH, "[]", 0, "one that is gone"));
    }
    step_result off = first_step("{}", "{}", "[]", "{\"model\":\"gone-1\",\"session\":{" SWITCHED_OFF("gamma") "}}", 1);
    expect_unserved(&off, "", "the provider gamma is switched off, so nothing serves gone-1: switch it on again in the interface, which "
                    INTERFACE_COMMAND " opens, or " PICK_ANOTHER, "one whose provider is switched off");
    step_result unasked = first_step_over("{}", CHOSEN, OFFERED, BOTH_RUNNING, picked, 0);
    walk = expect_step(&unasked, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"my-large\"}", "[]", 1, "one the host does not ask");
    step_result refused = reported_step(walk, BOTH_RUNNING, "{\"kind\":\"unasked\",\"message\":\"the provider alpha was switched off\"}");
    release_walk(expect_step(&refused, "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"the provider alpha was "
                             "switched off, so nothing serves my-large: " PICK_ANOTHER ", then send the prompt again\"" NO_RETRY "}}", NULL, 0,
                             "one the host does not ask"));
    release_walk(walk);
    step_result second = step_among(CHOSEN, OFFERED, "{\"model\":\"beta-large\"}", 0);
    release_walk(expect_step(&second, CALL_BETA, "[]", 1, "one that stands behind another"));
}

#define REFUSED_SAYING(message)                                                                                  \
    "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"" message "\"" NO_RETRY "}}"
#define PICK_ONE(how)                                                                                            \
    REFUSED_SAYING("my-large is offered by more than one provider: pick alpha:my-large or beta:my-large " how    \
                   ", then send the prompt again")

/** Whoever comes to offer a model gets no prompt that was meant for the one before. */
static void an_id_two_providers_offer_is_refused_naming_both(void) {
    static const char PLAIN[] = "{\"model\":\"my-large\"}";
    step_result listed = step_among("{}", BOTH_OFFER, PLAIN, 0);
    release_walk(expect_step(&listed, PICK_ONE("in the application's own list"), NULL, 0, "an id of two"));
    pick_model = "/pick";
    step_result commanded = step_among("{}", BOTH_OFFER, PLAIN, 0);
    pick_model = NULL;
    release_walk(expect_step(&commanded, PICK_ONE("with /pick"), NULL, 0, "an id of two, with a command"));
    step_result full = step_among("{}", BOTH_OFFER, "{\"model\":\"beta:my-large\"}", 0);
    release_walk(expect_step(&full, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"my-large\"}", "[]", 1, "a full id"));
}

#define ENTRY_AT(provider, model, derived)                                                                         \
    "{\"provider\":\"" provider "\",\"model\":\"" model "\",\"name\":\"" model "\",\"derived\":" derived "}"
#define MAY_BE_ANOTHERS(way_out)                                                                                  \
    "{\"kind\":\"reply\",\"reply\":{\"kind\":\"apiError\",\"status\":503,\"message\":\"alpha-large may be another provider's "  \
    "model too, as one has not answered yet which models it serves: " way_out "try again shortly\"}}"

/** What a provider answers next must not decide where a prompt goes, also once the round no longer waits for it. */
static void a_plain_id_is_not_sent_while_another_provider_is_asked(void) {
    const char *label = "a_plain_id_is_not_sent_while_another_provider_is_asked";
    static const char ALPHA[] = "[\"alpha\"]";
    static const char LATE[] = "{" UNANSWERED_YET("late") "}";
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha-large", 0, WAITS, label);
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha-large", 1, MAY_BE_ANOTHERS(""), label);
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha:alpha-large", 0, CALLS_ALPHA("alpha-large"), label);
    expect_while_asking("{" ALPHA_ALONE "," UNANSWERED_YET("late") "}", ALPHA_OFFERS, ALPHA, "alpha-large", 0, CALLS_ALPHA("alpha-large"), label);
    expect_while_asking("{" ALPHA_DERIVED "," UNANSWERED_YET("late") "}", ALPHA_OFFERS, ALPHA, REQUESTED, 0, CALLS_ALPHA("alpha-large"), label);
}

/** An application that takes only what its list holds lists a model of one provider by its own id, so the full one leads nowhere. */
static void the_full_id_is_named_only_where_the_application_takes_it(void) {
    const char *label = "the_full_id_is_named_only_where_the_application_takes_it";
    static const char ALPHA[] = "[\"alpha\"]";
    static const char LATE[] = "{" UNANSWERED_YET("late") "}";
    pick_model = "/pick";
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha-large", 1, MAY_BE_ANOTHERS(""), label);
    takes_model_id = 1;
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha-large", 1, MAY_BE_ANOTHERS("pick alpha:alpha-large with /pick, or "), label);
    pick_model = NULL;
    expect_while_asking(LATE, ALPHA_OFFERS, ALPHA, "alpha-large", 1, MAY_BE_ANOTHERS("ask for alpha:alpha-large, or "), label);
    takes_model_id = 0;
}

/** A count goes to no provider, so nothing it says can reach the wrong one. */
static void a_count_of_a_plain_id_is_estimated_while_another_provider_is_asked(void) {
    static const char *const MAPS[] = {"{" ASKING "}", "{" UNANSWERED_YET("late") "}"};
    for (size_t index = 0; index < sizeof MAPS / sizeof *MAPS; index++) {
        step_result counted = first_step_over("{}", MAPS[index], ALPHA_OFFERS, "[\"alpha\"]",
                                              "{\"model\":\"alpha-large\",\"operation\":\"countTokens\"}", 1);
        release_walk(expect_step(&counted, "{\"kind\":\"estimateTokens\"}", NULL, 0, MAPS[index]));
    }
}

#define UNSURE_START "forebay: Another provider may offer this model too: "
#define UNSURE_END " One provider has not said which models it serves."

/** One provider that is broken blocks no plain id, but the user is told whose answer they get. */
static void a_plain_id_is_served_past_a_silent_or_failed_provider_and_says_by_whom(void) {
    static const char *const MAPS[] = {"{" UNANSWERED "}", "{" UNANSWERED_YET("silent") "}"};
    static const char *const TEXTS[] = {
        "[{\"kind\":\"provider_unsure\",\"model\":\"alpha-large\",\"text\":\"" UNSURE_START "alpha answers alpha-large." UNSURE_END "\"}]",
        "[{\"kind\":\"provider_unsure\",\"model\":\"alpha-large\",\"text\":\"" UNSURE_START "alpha answers alpha-large, and asking for "
        "alpha:alpha-large keeps it there." UNSURE_END "\"}]"};
    for (size_t index = 0; index < 2 * sizeof MAPS / sizeof *MAPS; index++) {
        const char *map = MAPS[index / 2];
        takes_model_id = index % 2;
        step_result plain = first_step_over("{}", map, ALPHA_OFFERS, "[\"alpha\"]", "{\"model\":\"alpha-large\"}", 0);
        release_walk(expect_noticed_step(
            &plain, CALLS_ALPHA("alpha-large"),
            "[{\"level\":\"info\",\"message\":\"alpha serves alpha-large, though a provider has not said which models it serves\"}]",
            TEXTS[index % 2], 1, map));
        step_result full = first_step_over("{}", map, ALPHA_OFFERS, "[\"alpha\"]", "{\"model\":\"alpha:alpha-large\"}", 0);
        release_walk(expect_noticed_step(&full, CALLS_ALPHA("alpha-large"), "[]", "[]", 1, map));
    }
    takes_model_id = 0;
}

static void a_model_of_two_slots_at_two_providers_is_refused_naming_both(void) {
    const char *label = "a_model_of_two_slots_at_two_providers_is_refused_naming_both";
    static const char APART[] = "{\"large\":[" ENTRY_AT("alpha", "my-large", "false") "],\"small\":[" ENTRY_AT("beta", "my-large", "false") "]}";
    static const char BEHIND[] = "{\"large\":[" ENTRY_AT("alpha", "my-large", "false") "," ENTRY_AT("beta", "my-large", "false") "]}";
    step_result plain = step_among(APART, BOTH_OFFER, "{\"model\":\"my-large\"}", 0);
    release_walk(expect_step(&plain, REFUSED_SAYING("my-large is in your slots at more than one provider: pick alpha:my-large or "
                                                    "beta:my-large in the application's own list, then send the prompt again"),
                             NULL, 0, label));
    step_result full = step_among(APART, BOTH_OFFER, "{\"model\":\"beta:my-large\"}", 0);
    release_walk(expect_step(&full, "{\"kind\":\"callProvider\",\"provider\":\"beta\",\"model\":\"my-large\"}", "[]", 1, label));
    step_result behind = step_among(BEHIND, BOTH_OFFER, "{\"model\":\"my-large\"}", 0);
    release_walk(expect_step(&behind, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"my-large\"}", "[]", 1, label));
    static const char ALPHA_ONLY[] = "{\"alpha\":{\"models\":{\"my-large\":{}}},\"beta\":{\"models\":{}}}";
    step_result unlisted = step_among(APART, ALPHA_ONLY, "{\"model\":\"my-large\"}", 0);
    release_walk(expect_step(&unlisted, REFUSED_SAYING("my-large is in your slots at more than one provider: leave it at one of them in "
                                                       "routing.modelMap of /home/settings.json, then send the prompt again"),
                             NULL, 0, "an application that lists no full id"));
    takes_model_id = 1;
    step_result typed = step_among(APART, ALPHA_ONLY, "{\"model\":\"my-large\"}", 0);
    takes_model_id = 0;
    release_walk(expect_step(&typed, REFUSED_SAYING("my-large is in your slots at more than one provider: pick alpha:my-large or "
                                                    "beta:my-large in the application's own list, then send the prompt again"),
                             NULL, 0, "an application that takes one"));
}

#define STANDS_IN "\"large\":[" ENTRY_AT("alpha", "alpha-large", "true") "],\"default\":[" ENTRY_AT("alpha", "alpha-large", "true") "]"

/** A provider's name may begin like the application's own names, which are served by what stands in for them. */
static void a_full_id_that_reads_like_an_own_name_goes_to_no_other_provider(void) {
    const char *label = "a_full_id_that_reads_like_an_own_name_goes_to_no_other_provider";
    static const char ALPHA[] = "[\"alpha\"]";
    static const char FULL[] = "{\"model\":\"acme-login:large-9\"}";
    step_result left = first_step_over("{}", "{" STANDS_IN ",\"$routing.gone\":[" ENTRY_AT("acme-login", "large-8", "false") "]}", ALPHA_OFFERS,
                                       ALPHA, FULL, 1);
    expect_unserved(&left, "", "the provider acme-login is not running, so nothing serves acme-login:large-9" PICK_AGAIN, label);
    expect_while_asking("{" STANDS_IN "," ASKING "}", ALPHA_OFFERS, ALPHA, "acme-login:large-9", 0, WAITS, label);
    step_result waited = first_step_over("{}", "{" STANDS_IN "," ASKING "}", ALPHA_OFFERS, ALPHA, FULL, 1);
    expect_unserved_yet(&waited, "", "a provider has not answered yet which models it serves, so nothing serves acme-login:large-9"
                        ": try again shortly", label);
    step_result unknown = first_step_over("{}", "{" STANDS_IN "}", ALPHA_OFFERS, ALPHA, "{\"model\":\"acme-login:large-9\",\"session\":null}", 1);
    release_walk(expect_step(&unknown, "{\"kind\":\"askSession\"}", NULL, 0, label));
    step_result planned = first_step_over("{}", "{" STANDS_IN "}", ALPHA_OFFERS, ALPHA,
                                          "{\"model\":\"acme-login:large-9\",\"session\":{\"acme-login\":{\"reason\":\"it did not start\"}}}", 1);
    expect_unserved(&planned, "", "the provider acme-login is not running, as it did not start, so nothing serves acme-login:large-9" START_AGAIN,
                    label);
    step_result nobodys = first_step_over("{}", "{" STANDS_IN "}", ALPHA_OFFERS, ALPHA,
                                          "{\"model\":\"acme-login:large-9\",\"session\":{\"alpha\":{\"serving\":true,\"reason\":\"it serves\"}}}", 1);
    release_walk(expect_step(&nobodys, CALLS_ALPHA("alpha-large"), NULL, 1, label));
}

#define SMALL_AND_BETA "{\"small\":{\"models\":{\"7b\":{}}},\"beta\":{\"models\":{\"small:7b\":{},\"small:8b\":{}}}}"
#define CALLS(provider, model) "{\"kind\":\"callProvider\",\"provider\":\"" provider "\",\"model\":\"" model "\"}"

static void a_full_id_wins_over_a_model_of_that_very_id(void) {
    const char *label = "a_full_id_wins_over_a_model_of_that_very_id";
    static const char BOTH[] = "[\"small\",\"beta\"]";
    static const char SLOT[] = "{\"large\":[" ENTRY_AT("beta", "small:7b", "false") "]}";
    expect_while_asking("{}", SMALL_AND_BETA, BOTH, "small:7b", 0, CALLS("small", "7b"), label);
    expect_while_asking(SLOT, SMALL_AND_BETA, BOTH, "small:7b", 0, CALLS("small", "7b"), label);
    expect_while_asking("{}", SMALL_AND_BETA, BOTH, "beta:small:7b", 0, CALLS("beta", "small:7b"), label);
    step_result unlisted = first_step_over("{}", "{}", SMALL_AND_BETA, BOTH, "{\"model\":\"small:8b\",\"session\":{}}", 1);
    release_walk(expect_step(&unlisted, REFUSED_SAYING(NOBODY_OFFERS("small:8b")), NULL, 0, label));
    step_result left = first_step_over("{}", "{\"$routing.gone\":[" ENTRY_AT("small", "7b", "false") "]}",
                                       "{\"beta\":{\"models\":{\"small:7b\":{}}}}", "[\"beta\"]", "{\"model\":\"small:7b\"}", 1);
    expect_unserved(&left, "", "the provider small is not running, so nothing serves small:7b" START_AGAIN, label);
}

/** @implNote The first in order stands in where two offer it, so only the provider's name says whose answer it is. */
static void a_model_standing_in_for_its_own_name_is_told_with_its_provider(void) {
    step_result answer = step_among("{\"large\":[" ENTRY_AT("alpha", REQUESTED, "true") "]}",
                                    "{\"alpha\":{\"models\":{\"" REQUESTED "\":{}}},\"beta\":{\"models\":{\"" REQUESTED "\":{}}}}",
                                    "{\"model\":\"" REQUESTED "\"}", 0);
    release_walk(expect_noticed_step(
        &answer, CALLS_ALPHA(REQUESTED),
        "[{\"level\":\"info\",\"message\":\"alpha's " REQUESTED " serves " REQUESTED ", since the model map holds no choice for it\"}]",
        "[{\"kind\":\"healed\",\"model\":\"" REQUESTED "\",\"text\":\"Routing picked alpha's " REQUESTED " to serve " REQUESTED
        ", since the model map holds no choice for it.\"}]",
        1, "a_model_standing_in_for_its_own_name_is_told_with_its_provider"));
}

/** Another provider may be about to offer the model too, and only a full id says already whose is meant. */
static void only_a_full_id_waits_for_no_other_provider(void) {
    const char *label = "only_a_full_id_waits_for_no_other_provider";
    static const char ALPHA[] = "[\"alpha\"]";
    expect_while_asking("{" ASKING "}", ALPHA_OFFERS, ALPHA, "alpha-large", 0, WAITS, label);
    expect_while_asking("{" ASKING "}", ALPHA_OFFERS, ALPHA, "alpha-large", 1, MAY_BE_ANOTHERS(""), label);
    expect_while_asking("{" ASKING "}", ALPHA_OFFERS, ALPHA, "alpha:alpha-large", 0, CALLS_ALPHA("alpha-large"), label);
}

static void a_full_id_of_a_provider_that_left_is_refused_naming_it(void) {
    step_result left = first_step_over("{}", "{\"$routing.gone\":[{\"provider\":\"delta\",\"model\":\"other\",\"derived\":false},"
                                       "{\"provider\":\"gamma\",\"model\":\"my-large\",\"derived\":false}]}", BOTH_OFFER, BOTH_RUNNING,
                                       "{\"model\":\"gamma:my-large\"}", 1);
    expect_unserved(&left, "", "the provider gamma is not running, so nothing serves gamma:my-large" START_AGAIN, "a full id of one that left");
}

/** The one the user took out of the map meanwhile is not theirs any more. */
static void a_refusal_names_no_model_the_user_took_out(void) {
    const char *label = "a_refusal_names_no_model_the_user_took_out";
    step_result begun = step_among("{" ALPHA_ALONE "}", "{\"alpha\":{\"models\":{\"alpha-large\":{}}}}", "{\"model\":\"" REQUESTED "\"}", 0);
    forebay_walk *walk = expect_step(&begun, CALL_ALPHA, "[]", 1, label);
    step_result went = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, "[]", 1, label);
    standing_map = "{\"large\":[" ALPHA_ENTRY("alpha-newer") "]}";
    standing_catalog = "{\"alpha\":{\"models\":{\"my-large\":{}}}}";
    step_result gone = reported_step(looking, "[\"alpha\"]", NULL);
    release_walk(expect_step(&gone, NOT_OFFERED("alpha-newer is", "alpha does not offer it"), NULL, 0, label));
    release_walk(looking);
    release_walk(walk);
}

/** Where nothing the user put there can be named, the refusal names what was asked rather than nothing. */
static void a_refusal_always_names_a_model(void) {
    const char *label = "a_refusal_always_names_a_model";
    step_result begun = step_among("{" ALPHA_ALONE "}", "{\"alpha\":{\"models\":{\"alpha-large\":{}}}}", "{\"model\":\"" REQUESTED "\"}", 0);
    forebay_walk *walk = expect_step(&begun, CALL_ALPHA, "[]", 1, label);
    step_result went = reported_step(walk, "[\"alpha\"]", ALPHA_ANSWERED(410));
    forebay_walk *looking = expect_step(&went, REFRESH, "[]", 1, label);
    standing_map = "{\"large\":[" GAMMA_ENTRY "]}";
    standing_catalog = "{\"alpha\":{\"models\":{\"my-large\":{}}}}";
    step_result gone = reported_step(looking, "[\"alpha\"]", NULL);
    release_walk(expect_step(&gone, ALPHA_IS_GONE, NULL, 0, label));
    release_walk(looking);
    release_walk(walk);
}

static void a_refresh_finding_a_default_goes_to_it(void) {
    const char *label = "a_refresh_finding_a_default_goes_to_it";
    step_result first = requested_step("{}", BOTH_RUNNING);
    release_walk(expect_step(&first, REFRESH, "[]", 0, label));
    step_result refreshed = first_step("{}", DEFAULT_ENTRY, BOTH_RUNNING, "{\"model\":\"" REQUESTED "\"}", 1);
    release_walk(expect_step(&refreshed, CALL_ALPHA, "[]", 1, label));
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
        "[{\"level\":\"info\",\"message\":\"alpha's alpha-small serves " REQUESTED ", since the model map holds no choice for it\"}]",
        "[{\"kind\":\"healed\",\"model\":\"" REQUESTED "\",\"text\":\"Routing picked alpha's alpha-small to serve " REQUESTED
        ", since the model map holds no choice for it.\"}]",
        1, "resolve_notices_are_info_lines"));
}

static void a_default_the_user_chose_is_no_news(void) {
    step_result answer = requested_step(DEFAULT_ENTRY, BOTH_RUNNING);
    release_walk(expect_step(&answer, CALL_ALPHA, "[]", 1, "a_default_the_user_chose_is_no_news"));
}

static void a_healed_default_for_a_request_naming_no_model_names_the_request(void) {
    step_result answer = first_step("{}", DERIVED_DEFAULT, BOTH_RUNNING, "{}", 0);
    release_walk(expect_noticed_step(
        &answer, "{\"kind\":\"callProvider\",\"provider\":\"alpha\",\"model\":\"alpha-small\"}",
        "[{\"level\":\"info\",\"message\":\"alpha's alpha-small serves the request, since the model map holds no choice for it\"}]",
        "[{\"kind\":\"healed\",\"model\":\"\",\"text\":\"Routing picked alpha's alpha-small to serve the request, since "
        "the model map holds no choice for it.\"}]",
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
    step_result operation = first_step("{}", TWO_ENTRIES, BOTH_RUNNING, "{\"operation\":\"(unknown)\"}", 0);
    expect_malformed(&operation, "step with an operation the header does not name");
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
    argument.interface_command = INTERFACE_COMMAND;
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
    cJSON *catalog_json = offered_as_mapped(NO_CATALOG, map_json, providers_json);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.model = REQUESTED;
    argument.interface_command = INTERFACE_COMMAND;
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
    cJSON_Delete(catalog_json);
}

/** A first step sending REQUESTED to DERIVED_DEFAULT, which raises a notice, into `answer` as its size reaches. */
static spisor_status switched_step_into(forebay_step_answer *answer, spisor_refusal *refusal) {
    cJSON *profile_json = parsed("{}");
    cJSON *map_json = parsed(DERIVED_DEFAULT);
    cJSON *providers_json = parsed(BOTH_RUNNING);
    cJSON *catalog_json = offered_as_mapped(NO_CATALOG, map_json, providers_json);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    argument.providers = routing_texts_of(providers_json, &argument.provider_count);
    argument.profile = profile_of(profile_json);
    argument.slots = routing_slots_of(map_json, &argument.slot_count);
    argument.catalog = routing_catalog_of(catalog_json, &argument.catalog_count);
    argument.model = REQUESTED;
    argument.interface_command = INTERFACE_COMMAND;
    argument.settings_file = SETTINGS_FILE;
    spisor_status status = routing()->step(NULL, &argument, answer, refusal);
    routing_blocks_release();
    cJSON_Delete(profile_json);
    cJSON_Delete(map_json);
    cJSON_Delete(providers_json);
    cJSON_Delete(catalog_json);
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
        answer.notices[0].kind != FOREBAY_NOTICE_HEALED || strcmp(answer.notices[0].model, REQUESTED) != 0) {
        support_fail(label, "the step answered no healed notice for " REQUESTED);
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
    only_a_session_with_no_provider_and_no_map_goes_upstream();
    the_session_is_asked_for_before_a_request_goes_upstream_or_is_refused();
    a_provider_enabled_for_the_next_session_keeps_no_prompt();
    a_provider_that_may_still_come_keeps_every_prompt_and_is_waited_for();
    a_provider_that_will_not_come_keeps_every_prompt_and_says_why();
    a_session_that_cannot_be_told_keeps_every_prompt();
    a_provider_that_is_switched_off_keeps_every_prompt_and_says_how_to_go_on();
    without_a_settings_file_the_interface_alone_is_named();
    a_model_nothing_serves_is_refused_as_its_provider_stands();
    what_the_session_saw_of_a_provider_counts_before_its_layer();
    a_mapped_model_whose_provider_is_gone_is_refused_naming_it();
    a_model_of_no_slot_is_refused_while_another_is_mapped();
    a_provider_that_left_keeps_every_model_from_the_upstream();
    a_provider_that_left_is_named_beside_one_that_runs();
    a_provider_that_has_not_answered_is_waited_for_once_then_named_so();
    a_provider_silent_past_its_wait_is_the_users_to_end();
    a_model_whose_provider_answered_waits_for_no_other();
    a_model_another_answer_may_move_waits_for_the_round_once();
    a_model_that_moves_to_another_provider_is_told_of();
    a_model_the_same_fallback_serves_again_has_not_moved();
    what_the_proxy_answers_itself_goes_upstream_from_a_bare_session_alone();
    an_unreadable_map_refuses_every_prompt_saying_why();
    a_count_of_a_served_model_is_estimated_and_logged_so();
    another_prompt_is_refused_in_every_session_but_a_bare_one();
    a_model_whose_provider_left_falls_to_a_default_that_runs();
    a_decoded_pass_through_passes_through();
    a_served_first_entry_is_done_without_a_notice();
    a_thrown_entry_falls_through();
    a_fallback_serving_is_logged();
    the_last_entry_says_no_entry_is_left();
    a_plain_failure_is_answered_with_end_to_end_headers();
    a_failures_wait_is_answered_as_retry_after_rounded_up();
    a_failures_wait_replaces_the_retry_after_its_headers_hold();
    a_failures_repeated_headers_are_all_answered();
    a_failure_naming_no_wait_keeps_its_headers();
    a_rate_limited_entry_falls_through();
    a_provider_that_cannot_serve_gives_way_to_the_next_entry();
    a_failure_nobody_can_stand_in_for_is_the_clients();
    a_model_that_went_is_asked_for_once_more();
    a_chosen_model_that_is_gone_is_an_error_that_names_it();
    the_next_of_the_users_order_answers_for_one_that_is_gone();
    a_chosen_model_nobody_lists_yet_waits_for_who_is_still_asked();
    a_model_that_goes_during_a_request_leads_to_no_other_of_its_provider();
    no_target_is_asked_twice_for_one_request();
    a_request_that_runs_follows_the_map();
    a_target_the_host_does_not_ask_is_passed_over();
    a_request_waits_once_for_what_a_changed_map_names();
    a_refused_key_nobody_stands_in_for_is_told_as_the_providers();
    a_refused_request_is_told_in_the_vendors_words();
    a_long_reason_is_cut_between_two_characters();
    exhaustion_after_a_limit_answers_rate_limited();
    a_limits_repeated_headers_are_all_answered();
    the_reset_of_who_answers_again_first_is_kept();
    milliseconds_win_over_retry_after_in_a_report();
    a_limited_account_hands_the_request_to_the_next_one();
    every_fault_of_an_account_moves_on_and_no_other_does();
    each_account_is_asked_once_and_then_the_next_entry();
    limited_accounts_end_with_the_limit_that_ends_first();
    a_refused_key_is_told_naming_its_account();
    a_moments_failure_is_not_told_as_the_limit_of_another_account();
    a_limit_of_a_moment_is_waited_out_once_on_the_same_account();
    an_account_that_was_waited_for_is_known_without_being_named();
    a_target_taken_out_is_asked_on_no_other_account();
    a_second_provider_that_comes_meanwhile_takes_no_request_away();
    a_failure_of_the_last_account_is_the_clients();
    a_request_at_fault_is_the_clients_behind_a_limit_too();
    the_next_entry_has_accounts_of_its_own();
    accounts_are_reported_only_when_they_were_asked_for();
    a_missing_provider_is_skipped_without_a_call();
    a_chain_of_missing_providers_never_calls_one();
    an_empty_chain_asks_for_a_refresh_once();
    a_picked_model_is_replaced_by_nothing_but_what_stands_behind_it();
    an_id_two_providers_offer_is_refused_naming_both();
    only_a_full_id_waits_for_no_other_provider();
    a_plain_id_is_not_sent_while_another_provider_is_asked();
    the_full_id_is_named_only_where_the_application_takes_it();
    a_count_of_a_plain_id_is_estimated_while_another_provider_is_asked();
    a_plain_id_is_served_past_a_silent_or_failed_provider_and_says_by_whom();
    a_model_of_two_slots_at_two_providers_is_refused_naming_both();
    a_full_id_that_reads_like_an_own_name_goes_to_no_other_provider();
    a_full_id_wins_over_a_model_of_that_very_id();
    a_model_standing_in_for_its_own_name_is_told_with_its_provider();
    a_full_id_of_a_provider_that_left_is_refused_naming_it();
    a_refusal_names_no_model_the_user_took_out();
    a_refusal_always_names_a_model();
    a_refresh_finding_a_default_goes_to_it();
    a_fallback_to_the_same_model_at_another_provider_names_both_providers();
    a_fallback_from_the_model_the_request_names_says_the_request();
    resolve_notices_are_info_lines();
    a_default_the_user_chose_is_no_news();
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

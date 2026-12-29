#include <stdlib.h>
#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "routing_answers.h"
#include "routing_arguments.h"
#include "routing_definition.h"
#include "routing_own_service.h"
#include "routing_servers.h"
#include "routing_step.h"
#include "routing_vendor_reason.h"
#include "spisor/allocation.h"

#define STEP_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, report)
#define STEP_OPERATION_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, operation)
#define STEP_SERVERS_AWAITED_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, servers_awaited)
#define STEP_SERVERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, servers)
#define STEP_SESSION_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, session)
#define STEP_OWN_SERVICE_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, own_service)
#define STEP_PICK_MODEL_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, pick_model)
#define STEP_TAKES_MODEL_ID_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_argument, takes_model_id)
#define PLAN_SHAPE SPISOR_SHAPE_THROUGH(forebay_session_plan, unknown_fix)
#define STEP_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, storage)
#define STEP_OUTPUT_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, output)
#define STEP_NOTICES_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, notice_count)
#define STEP_OWN_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, closes_connection)
#define STEP_ACCOUNT_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, account)
#define STEP_WAIT_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, wait_milliseconds)
#define STEP_LEARNED_SHAPE SPISOR_SHAPE_THROUGH(forebay_step_answer, learned)
#define REPORT_SHAPE SPISOR_SHAPE_THROUGH(forebay_report, now)
#define REPORT_ACCOUNTS_SHAPE SPISOR_SHAPE_THROUGH(forebay_report, account_count)
#define REPORT_PLUGIN_SHAPE SPISOR_SHAPE_THROUGH(forebay_report, plugin)

#define REFUSED_REQUEST 403

struct forebay_walk {
    cJSON *tree;
};

static uint32_t step_kind_of(const char *kind) {
    static const char *const kinds[] = {"passThrough", "refreshModels", "callProvider",  "reply",
                                        "endStream",   "done",          "estimateTokens", "answerHere", "askSession",
                                        "callOwnService", "answerOwnService", "listAccounts", "wait", "readServers"};
    for (uint32_t index = 0; kind != NULL && index < sizeof kinds / sizeof kinds[0]; index++) {
        if (strcmp(kinds[index], kind) == 0) {
            return FOREBAY_STEP_PASS_THROUGH + index;
        }
    }
    return 0;
}

static int fill_reply(void **storage, const cJSON *reply, forebay_step_answer *answer) {
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(reply, "resetAt");
    answer->reply_kind = routing_reply_kind(reply);
    answer->status = (uint32_t)routing_number(reply, "status");
    answer->has_reset_at = cJSON_IsNumber(reset_at) ? 1u : 0u;
    answer->reset_at = cJSON_IsNumber(reset_at) ? reset_at->valuedouble : 0;
    return routing_read_text(storage, reply, "message", &answer->message) &&
           routing_read_pairs(storage, cJSON_GetObjectItemCaseSensitive(reply, "headers"), &answer->headers,
                              &answer->header_count);
}

static int fill_kind(void **storage, const cJSON *step, forebay_step_answer *answer) {
    const cJSON *event = cJSON_GetObjectItemCaseSensitive(step, "event");
    const cJSON *reply = cJSON_GetObjectItemCaseSensitive(step, "reply");
    answer->kind = step_kind_of(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(step, "kind")));
    if (!routing_read_text(storage, step, "provider", &answer->provider) ||
        !routing_read_text(storage, step, "model", &answer->model)) {
        return 0;
    }
    if (event != NULL) {
        return routing_read_text(storage, event, "errorType", &answer->error_type) &&
               routing_read_text(storage, event, "message", &answer->message);
    }
    return reply == NULL || fill_reply(storage, reply, answer);
}

/** Takes the result's walk into a handle of its own; 0 when memory runs out, the walk then left in the result. */
static int take_walk(cJSON *result, forebay_step_answer *answer) {
    if (cJSON_GetObjectItemCaseSensitive(result, "walk") == NULL) {
        return 1;
    }
    forebay_walk *walk = spisor_memory_allocate(sizeof *walk);
    if (walk == NULL) {
        return 0;
    }
    walk->tree = cJSON_DetachItemFromObjectCaseSensitive(result, "walk");
    answer->walk = walk;
    return 1;
}

/** How far an answer reaches: through the last member its size does, else through its first shape. */
static size_t answer_shape(const forebay_step_answer *answer) {
    if (spisor_has_shape(answer->size, STEP_LEARNED_SHAPE)) {
        return STEP_LEARNED_SHAPE;
    }
    if (spisor_has_shape(answer->size, STEP_WAIT_SHAPE)) {
        return STEP_WAIT_SHAPE;
    }
    if (spisor_has_shape(answer->size, STEP_ACCOUNT_SHAPE)) {
        return STEP_ACCOUNT_SHAPE;
    }
    if (spisor_has_shape(answer->size, STEP_OWN_SHAPE)) {
        return STEP_OWN_SHAPE;
    }
    if (spisor_has_shape(answer->size, STEP_NOTICES_SHAPE)) {
        return STEP_NOTICES_SHAPE;
    }
    return spisor_has_shape(answer->size, STEP_OUTPUT_SHAPE) ? STEP_OUTPUT_SHAPE : STEP_ANSWER_SHAPE;
}

/** The notices an answer already counts, 0 for one whose size stops short of them. */
static size_t notices_held(const forebay_step_answer *answer) {
    return answer_shape(answer) >= STEP_NOTICES_SHAPE ? answer->notice_count : 0;
}

static uint32_t notice_kind_of(const char *kind) {
    static const char *const kinds[] = {"model_switched", "healed", "fallback", "rate_limited", "provider_changed",
                                        "login_refused", "key_refused", "login_missing",
                                        "provider_unsure"};
    for (uint32_t index = 0; kind != NULL && index < sizeof kinds / sizeof kinds[0]; index++) {
        if (strcmp(kinds[index], kind) == 0) {
            return FOREBAY_NOTICE_MODEL_SWITCHED + index;
        }
    }
    return 0;
}

/** The step's notices into an answer reaching them; 0 when memory runs out, the answer's notices then unset. */
static int fill_notices(void **storage, const cJSON *notices, forebay_step_answer *answer) {
    size_t total = (size_t)cJSON_GetArraySize(notices);
    forebay_notice *read = NULL;
    const cJSON *item = NULL;
    size_t index = 0;
    if (answer_shape(answer) < STEP_NOTICES_SHAPE) {
        return 1;
    }
    read = forebay_storage_array(storage, total, sizeof *read);
    if (total > 0 && read == NULL) {
        return 0;
    }
    cJSON_ArrayForEach(item, notices) {
        forebay_notice *notice = &read[index++];
        notice->kind = notice_kind_of(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "kind")));
        if (!routing_read_text(storage, item, "model", &notice->model) ||
            !routing_read_text(storage, item, "text", &notice->text)) {
            return 0;
        }
    }
    answer->notices = read;
    answer->notice_count = total;
    return 1;
}

/** The step's `output` into an answer reaching it, filled last since it cannot fail and a failed fill leaves none. */
static void fill_output(const cJSON *step, forebay_step_answer *answer) {
    const char *output = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(step, "output"));
    if (answer_shape(answer) != STEP_ANSWER_SHAPE) {
        answer->has_output = output != NULL ? 1u : 0u;
        answer->output = output != NULL ? strtoull(output, NULL, 10) : 0;
    }
}

/** What a request of a model set to the own login needs, into an answer reaching it; filled last, as the output is. */
static void fill_own(const cJSON *result, const cJSON *step, forebay_step_answer *answer) {
    const char *most = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(step, "mostOutput"));
    const cJSON *rest_until = cJSON_GetObjectItemCaseSensitive(result, "restUntil");
    if (answer_shape(answer) >= STEP_OWN_SHAPE) {
        answer->is_login_refused = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "isLoginRefused")) ? 1u : 0u;
        answer->closes_connection = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "isStandingIn")) ? 1u : 0u;
        answer->has_most_output = most != NULL ? 1u : 0u;
        answer->most_output = most != NULL ? strtoull(most, NULL, 10) : 0;
        answer->has_rest_until = rest_until != NULL ? 1u : 0u;
        answer->rest_until = rest_until != NULL ? rest_until->valuedouble : 0;
    }
}

/** The account a call is to be served on, into an answer reaching it; 0 when memory runs out. */
static int fill_account(const cJSON *step, forebay_step_answer *answer) {
    return answer_shape(answer) < STEP_ACCOUNT_SHAPE ||
           routing_read_text(&answer->storage, step, "account", &answer->account);
}

static void fill_wait(const cJSON *step, forebay_step_answer *answer) {
    const cJSON *wait = cJSON_GetObjectItemCaseSensitive(step, "wait");
    if (wait != NULL && answer_shape(answer) >= STEP_WAIT_SHAPE) {
        answer->wait_milliseconds = wait->valuedouble;
    }
}

/** Who served a model, into an answer reaching it; 0 when memory runs out. */
static int fill_learned(const cJSON *learned, forebay_step_answer *answer) {
    if (learned == NULL || answer_shape(answer) < STEP_LEARNED_SHAPE) {
        return 1;
    }
    forebay_server *server = forebay_storage_array(&answer->storage, 1, sizeof *server);
    answer->learned = server;
    if (server == NULL) {
        return 0;
    }
    server->at = routing_number(learned, "at");
    server->is_unread = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(learned, "isUnread")) ? 1u : 0u;
    return routing_read_text(&answer->storage, learned, "model", &server->model) &&
           routing_read_text(&answer->storage, learned, "provider", &server->provider) &&
           routing_read_text(&answer->storage, learned, "plugin", &server->plugin);
}

static int fill_step(const cJSON *result, void *filled) {
    forebay_step_answer *answer = filled;
    const cJSON *step = cJSON_GetObjectItemCaseSensitive(result, "step");
    if (!fill_kind(&answer->storage, step, answer) || !fill_account(step, answer) ||
        !routing_read_log(&answer->storage, cJSON_GetObjectItemCaseSensitive(result, "log"), &answer->log,
                          &answer->log_count) ||
        !fill_notices(&answer->storage, cJSON_GetObjectItemCaseSensitive(result, "notices"), answer) ||
        !fill_learned(cJSON_GetObjectItemCaseSensitive(result, "learned"), answer) ||
        !take_walk((cJSON *)result, answer)) {
        return 0;
    }
    fill_output(step, answer);
    fill_wait(step, answer);
    fill_own(result, step, answer);
    return 1;
}

static uint32_t operation_of(const forebay_step_argument *argument) {
    int is_unnamed = !spisor_has_shape(argument->size, STEP_OPERATION_SHAPE) || argument->operation == 0;
    return is_unnamed ? FOREBAY_OPERATION_MESSAGE : argument->operation;
}

/** The host's record of who served each model last, NULL when it hands none. */
static forebay_servers *servers_of(const forebay_step_argument *argument) {
    return spisor_has_shape(argument->size, STEP_SERVERS_SHAPE) ? argument->servers : NULL;
}

/** Adds who served the model asked for last, when that is known; 0 when memory runs out. */
static int add_server(cJSON *call, const forebay_step_argument *argument) {
    forebay_servers *servers = servers_of(argument);
    int is_awaited = spisor_has_shape(argument->size, STEP_SERVERS_AWAITED_SHAPE) && argument->servers_awaited != 0;
    return servers == NULL || argument->model == NULL ||
           (routing_servers_tell(servers, argument->model, call) &&
            (!is_awaited || cJSON_AddTrueToObject(call, "isRecordAwaited") != NULL));
}

/** The session's providers as the host tells them, NULL when it was not asked and for an argument ending before them. */
static const forebay_session_plan *plan_of(const forebay_step_argument *argument) {
    return spisor_has_shape(argument->size, STEP_SESSION_SHAPE) ? argument->session : NULL;
}

/** What the host tells of the application's own service, NULL for nothing and for an argument ending before it. */
static const forebay_own_service *own_service_of(const forebay_step_argument *argument) {
    return spisor_has_shape(argument->size, STEP_OWN_SERVICE_SHAPE) ? argument->own_service : NULL;
}

/** Adds the own service to a call when the host told of it; 0 when memory runs out. */
static int add_own_service(cJSON *call, const forebay_step_argument *argument) {
    const forebay_own_service *service = own_service_of(argument);
    return service == NULL || routing_add_json(call, "own", routing_own_service_json(service));
}

static cJSON *planned_json(const forebay_planned_provider *provider) {
    cJSON *json = cJSON_CreateObject();
    if (json == NULL || cJSON_AddStringToObject(json, "id", provider->id) == NULL ||
        cJSON_AddBoolToObject(json, "serving", provider->is_serving != 0) == NULL ||
        cJSON_AddBoolToObject(json, "awaited", provider->is_awaited != 0) == NULL ||
        cJSON_AddBoolToObject(json, "next", provider->is_next_session != 0) == NULL ||
        cJSON_AddBoolToObject(json, "off", provider->is_switched_off != 0) == NULL ||
        cJSON_AddBoolToObject(json, "unwanted", provider->is_unwanted != 0) == NULL ||
        cJSON_AddStringToObject(json, "reason", provider->reason) == NULL) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

static cJSON *plan_json(const forebay_session_plan *plan) {
    cJSON *json = cJSON_CreateObject();
    cJSON *planned = json == NULL ? NULL : cJSON_AddArrayToObject(json, "planned");
    int built = planned != NULL &&
                (plan->unknown == NULL || cJSON_AddStringToObject(json, "unknown", plan->unknown) != NULL) &&
                (plan->unknown_fix == NULL || cJSON_AddStringToObject(json, "unknownFix", plan->unknown_fix) != NULL);
    for (size_t index = 0; built && index < plan->provider_count; index++) {
        cJSON *provider = planned_json(&plan->providers[index]);
        built = provider != NULL && cJSON_AddItemToArray(planned, provider);
    }
    if (!built) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

static cJSON *request_json(const forebay_step_argument *argument) {
    static const char *const operations[] = {"message", "countTokens", "otherPrompt", "answeredHere"};
    cJSON *request = cJSON_CreateObject();
    if (request == NULL ||
        cJSON_AddStringToObject(request, "operation",
                                operations[operation_of(argument) - FOREBAY_OPERATION_MESSAGE]) == NULL ||
        (argument->model != NULL && cJSON_AddStringToObject(request, "model", argument->model) == NULL) ||
        (argument->pass_through && cJSON_AddTrueToObject(request, "passThrough") == NULL)) {
        cJSON_Delete(request);
        return NULL;
    }
    return request;
}

static cJSON *wording_json(const forebay_step_argument *argument) {
    cJSON *wording = cJSON_CreateObject();
    if (wording == NULL || cJSON_AddStringToObject(wording, "interfaceCommand", argument->interface_command) == NULL ||
        (argument->settings_file != NULL && cJSON_AddStringToObject(wording, "settingsFile", argument->settings_file) == NULL)) {
        cJSON_Delete(wording);
        return NULL;
    }
    return wording;
}

/** Adds what a model is resolved over; 0 when memory runs out. */
static int add_map(cJSON *call, const forebay_step_argument *argument) {
    return routing_add_json(call, "profile", routing_profile_json(argument->profile)) &&
           routing_add_json(call, "map", routing_slots_json(argument->slots, argument->slot_count)) &&
           routing_add_json(call, "models", routing_catalog_json(argument->catalog, argument->catalog_count));
}

static int add_pick(cJSON *call, const forebay_step_argument *argument) {
    int is_named = spisor_has_shape(argument->size, STEP_PICK_MODEL_SHAPE) && argument->pick_model != NULL;
    int takes_id = spisor_has_shape(argument->size, STEP_TAKES_MODEL_ID_SHAPE) && argument->takes_model_id != 0;
    return (!is_named || cJSON_AddStringToObject(call, "pickModel", argument->pick_model) != NULL) &&
           (!takes_id || cJSON_AddTrueToObject(call, "takesModelId") != NULL);
}

static cJSON *first_step_json(const forebay_step_argument *argument) {
    const forebay_session_plan *plan = plan_of(argument);
    cJSON *call = cJSON_CreateObject();
    if (call == NULL ||
        !routing_add_json(call, "providers", routing_texts_json(argument->providers, argument->provider_count)) ||
        !add_map(call, argument) ||
        !routing_add_json(call, "request", request_json(argument)) ||
        !routing_add_json(call, "refreshed", cJSON_CreateBool(argument->refreshed != 0)) ||
        (plan != NULL && !routing_add_json(call, "session", plan_json(plan))) || !add_own_service(call, argument) ||
        !add_pick(call, argument) || !add_server(call, argument) || !routing_add_json(call, "wording", wording_json(argument))) {
        cJSON_Delete(call);
        return NULL;
    }
    return call;
}

/**
 * Adds the `message` of a throw or a broken stream, or the `reason` a refused request's body gives; 0 when memory runs out.
 *
 * @implNote A walk is copied at every step, so of a body only what is told goes along.
 */
static int add_message(cJSON *json, const forebay_report *report) {
    if (report->kind != FOREBAY_REPORT_FAILURE) {
        return report->message == NULL || cJSON_AddStringToObject(json, "message", report->message) != NULL;
    }
    char *reason = report->status == REFUSED_REQUEST ? routing_vendor_reason(report->message) : NULL;
    int added = reason == NULL || cJSON_AddStringToObject(json, "reason", reason) != NULL;
    spisor_memory_release(reason);
    return added;
}

static int reaches_accounts(const forebay_report *report) {
    return spisor_has_shape(report->size, REPORT_ACCOUNTS_SHAPE);
}

static cJSON *account_json(const forebay_provider_account *account) {
    cJSON *json = cJSON_CreateObject();
    if (json == NULL || cJSON_AddStringToObject(json, "id", account->id) == NULL ||
        cJSON_AddBoolToObject(json, "available", account->available != 0) == NULL ||
        (account->knows_available_at != 0 &&
         cJSON_AddNumberToObject(json, "availableAt", account->available_at) == NULL)) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

static cJSON *accounts_json(const forebay_report *report) {
    cJSON *json = cJSON_CreateArray();
    for (size_t index = 0; json != NULL && index < report->account_count; index++) {
        if (!service_push(json, account_json(&report->accounts[index]))) {
            cJSON_Delete(json);
            return NULL;
        }
    }
    return json;
}

/** Adds the account and the accounts of a report reaching them; 0 when memory runs out. */
static int add_accounts(cJSON *json, const forebay_report *report) {
    return !reaches_accounts(report) ||
           ((report->account == NULL || cJSON_AddStringToObject(json, "account", report->account) != NULL) &&
            (report->kind != FOREBAY_REPORT_ACCOUNTS || routing_add_json(json, "accounts", accounts_json(report))));
}

static int add_plugin(cJSON *json, const forebay_report *report) {
    return !spisor_has_shape(report->size, REPORT_PLUGIN_SHAPE) || report->plugin == NULL ||
           cJSON_AddStringToObject(json, "plugin", report->plugin) != NULL;
}

static cJSON *report_json(const forebay_report *report) {
    static const char *const kinds[] = {"response", "streamed", "streamFailed", "thrown", "failure", "unasked", "accounts", "waited"};
    cJSON *json = cJSON_CreateObject();
    if (json == NULL || cJSON_AddStringToObject(json, "kind", kinds[report->kind - FOREBAY_REPORT_RESPONSE]) == NULL ||
        cJSON_AddBoolToObject(json, "afterBytes", report->after_bytes != 0) == NULL ||
        !add_message(json, report) ||
        cJSON_AddNumberToObject(json, "status", report->status) == NULL ||
        !routing_add_json(json, "headers", routing_repeated_pairs_json(report->headers, report->header_count)) ||
        (report->has_retry_after &&
         cJSON_AddNumberToObject(json, "retryAfterMilliseconds", report->retry_after_milliseconds) == NULL) ||
        cJSON_AddNumberToObject(json, "now", report->now) == NULL || !add_accounts(json, report) || !add_plugin(json, report)) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

/** @implNote The walk goes in by reference: routing's decisions only read it, which keeps it unchanged. */
static cJSON *later_step_json(const forebay_step_argument *argument) {
    cJSON *call = cJSON_CreateObject();
    if (call == NULL || !routing_add_json(call, "walk", cJSON_CreateObjectReference(argument->walk->tree->child)) ||
        !routing_add_json(call, "providers", routing_texts_json(argument->providers, argument->provider_count)) ||
        (argument->report != NULL && !routing_add_json(call, "report", report_json(argument->report))) ||
        !add_map(call, argument) || !add_own_service(call, argument) || !add_pick(call, argument)) {
        cJSON_Delete(call);
        return NULL;
    }
    return call;
}

static int is_http_status(uint32_t status) {
    return status == 0 || (status >= 100 && status <= 599);
}

static int are_accounts(const forebay_report *report) {
    if (!reaches_accounts(report)) {
        return report->kind != FOREBAY_REPORT_ACCOUNTS;
    }
    if (report->accounts == NULL && report->account_count > 0) {
        return 0;
    }
    for (size_t index = 0; index < report->account_count; index++) {
        if (report->accounts[index].id == NULL || !forebay_is_finite(report->accounts[index].available_at)) {
            return 0;
        }
    }
    return 1;
}

/** Whether the report is of what the walk's last step asked for: the accounts, a wait, or how a call went. */
static int is_what_was_asked(const forebay_walk *walk, const forebay_report *report) {
    int were_accounts_asked = cJSON_GetObjectItemCaseSensitive(walk->tree, "failed") != NULL;
    int was_wait_asked = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(walk->tree, "isWaiting"));
    return were_accounts_asked == (report->kind == FOREBAY_REPORT_ACCOUNTS) && was_wait_asked == (report->kind == FOREBAY_REPORT_WAITED);
}

static int is_report(const forebay_report *report) {
    return report != NULL && spisor_has_shape(report->size, REPORT_SHAPE) && report->kind >= FOREBAY_REPORT_RESPONSE &&
           report->kind <= FOREBAY_REPORT_WAITED && are_accounts(report) && routing_are_pairs(report->headers, report->header_count) &&
           is_http_status(report->status) && forebay_is_finite(report->retry_after_milliseconds) &&
           forebay_is_finite(report->now);
}

static int is_plan(const forebay_session_plan *plan) {
    if (plan == NULL) {
        return 1;
    }
    if (!spisor_has_shape(plan->size, PLAN_SHAPE) || (plan->providers == NULL && plan->provider_count > 0)) {
        return 0;
    }
    for (size_t index = 0; index < plan->provider_count; index++) {
        if (plan->providers[index].id == NULL || plan->providers[index].reason == NULL) {
            return 0;
        }
    }
    return 1;
}

static int is_map(const forebay_step_argument *argument) {
    return routing_is_profile(argument->profile, 0) && routing_are_slots(argument->slots, argument->slot_count) &&
           routing_is_catalog(argument->catalog, argument->catalog_count);
}

/** Whether a walk goes on with the report of its last call, or anew after the refresh a step asked for. */
static int is_later_step(const forebay_step_argument *argument) {
    int is_resumed = argument->report == NULL && argument->refreshed &&
                     cJSON_GetObjectItemCaseSensitive(argument->walk->tree, "gone") != NULL;
    return is_map(argument) && (is_resumed || (is_report(argument->report) && is_what_was_asked(argument->walk, argument->report)));
}

static int is_first_step(const forebay_step_argument *argument) {
    return is_map(argument) && argument->interface_command != NULL && operation_of(argument) <= FOREBAY_OPERATION_ANSWERED_HERE &&
           is_plan(plan_of(argument));
}

/** Has the record know what the step learned, or takes the answer back when memory runs out. */
static spisor_status learn(forebay_servers *servers, forebay_step_answer *answer) {
    int is_new = servers != NULL && answer_shape(answer) >= STEP_LEARNED_SHAPE && answer->learned != NULL;
    if (!is_new || routing_servers_learn(servers, answer->learned)) {
        return SPISOR_OK;
    }
    routing_release_walk(NULL, answer->walk);
    routing_release_step_answer(NULL, answer);
    return SPISOR_OUT_OF_MEMORY;
}

spisor_status routing_step(void *context, const forebay_step_argument *argument, forebay_step_answer *answer,
                           spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, STEP_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, STEP_ANSWER_SHAPE,
                                        answer->header_count | answer->log_count | notices_held(answer)) ||
        answer->walk != NULL) {
        return spisor_refuse_shape(refusal, "routing's step");
    }
    const forebay_own_service *own_service = own_service_of(argument);
    if (own_service != NULL && !routing_is_own_service(own_service)) {
        return forebay_refuse_member(refusal, "own_service", "complete, with every text set and every number finite");
    }
    if (!routing_are_texts(argument->providers, argument->provider_count) ||
        (argument->walk == NULL ? !is_first_step(argument) : !is_later_step(argument))) {
        return forebay_refuse_member(refusal, argument->walk == NULL ? "a first step's members" : "the map or report",
                                     argument->walk == NULL ? "complete, with every text set"
                                                            : "complete, with a forebay_report of what the step asked for "
                                                              "and every number in range, or none once `refreshed`");
    }
    cJSON *call = argument->walk == NULL ? first_step_json(argument) : later_step_json(argument);
    spisor_status status =
        routing_decide(routing_step_call, call, fill_step, answer, &answer->storage, answer_shape(answer), refusal);
    return status == SPISOR_OK ? learn(servers_of(argument), answer) : status;
}

void routing_release_walk(void *context, forebay_walk *walk) {
    (void)context;
    if (walk != NULL) {
        cJSON_Delete(walk->tree);
        spisor_memory_release(walk);
    }
}

void routing_release_step_answer(void *context, forebay_step_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, STEP_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, answer_shape(answer));
    }
}

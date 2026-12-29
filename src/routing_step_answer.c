#include "routing_step_answer.h"

#include "spisor/allocation.h"

#include <math.h>

#include "ascii_case.h"
#include "routing_headers.h"
#include "routing_next_account.h"

#define MID_STREAM_ERROR_TYPE "api_error"
#define RETRY_AFTER "retry-after"
#define SHOULD_RETRY "x-should-retry"

cJSON *routing_kind_step(const char *kind) {
    cJSON *step = cJSON_CreateObject();
    if (step == NULL || cJSON_AddStringToObject(step, "kind", kind) == NULL) {
        cJSON_Delete(step);
        return NULL;
    }
    return step;
}

static cJSON *step_carrying(const char *kind, const char *name, cJSON *item) {
    cJSON *step = routing_kind_step(kind);
    if (step == NULL) {
        cJSON_Delete(item);
        return NULL;
    }
    if (!service_add(step, name, item)) {
        cJSON_Delete(step);
        return NULL;
    }
    return step;
}

cJSON *routing_reply_step(const char *kind, int status, const char *message) {
    cJSON *reply = routing_kind_step(kind);
    char *line = routing_on_one_line(message);
    int is_whole = reply != NULL && line != NULL && cJSON_AddNumberToObject(reply, "status", status) != NULL &&
                   cJSON_AddStringToObject(reply, "message", line) != NULL;
    spisor_memory_release(line);
    if (!is_whole) {
        cJSON_Delete(reply);
        return NULL;
    }
    return step_carrying("reply", "reply", reply);
}

/** @implNote The clients of Anthropic and OpenAI repeat a 503 for over a minute, showing nothing, unless told so. */
cJSON *routing_final_reply_step(const char *kind, int status, const char *message) {
    cJSON *step = routing_reply_step(kind, status, message);
    cJSON *headers = cJSON_CreateObject();
    if (step == NULL || headers == NULL || cJSON_AddStringToObject(headers, SHOULD_RETRY, "false") == NULL) {
        cJSON_Delete(headers);
        cJSON_Delete(step);
        return NULL;
    }
    if (!service_add(cJSON_GetObjectItemCaseSensitive(step, "reply"), "headers", headers)) {
        cJSON_Delete(step);
        return NULL;
    }
    return step;
}

cJSON *routing_end_stream_step(const char *message) {
    cJSON *event = cJSON_CreateObject();
    if (event == NULL || cJSON_AddStringToObject(event, "event", "error") == NULL ||
        cJSON_AddStringToObject(event, "errorType", MID_STREAM_ERROR_TYPE) == NULL ||
        cJSON_AddStringToObject(event, "message", message) == NULL) {
        cJSON_Delete(event);
        return NULL;
    }
    return step_carrying("endStream", "event", event);
}

/** A step of the kind naming the entry's provider and model. */
static cJSON *entry_step(const char *kind, const step_walk *walk) {
    cJSON *step = routing_kind_step(kind);
    if (step == NULL ||
        cJSON_AddStringToObject(step, "provider", routing_walk_provider(walk, walk->index)) == NULL ||
        cJSON_AddStringToObject(step, "model", routing_walk_model(walk, walk->index)) == NULL) {
        cJSON_Delete(step);
        return NULL;
    }
    return step;
}

cJSON *routing_list_accounts_step(const step_walk *walk) {
    return entry_step("listAccounts", walk);
}

cJSON *routing_call_provider_step(const step_walk *walk) {
    cJSON *step = entry_step("callProvider", walk);
    const char *account = routing_failed_account(walk);
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(walk->chain, walk->index), "output");
    const cJSON *most = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(walk->chain, walk->index), "mostOutput");
    if (step == NULL || (account != NULL && cJSON_AddStringToObject(step, "account", account) == NULL) ||
        (output != NULL && !service_add(step, "output", cJSON_Duplicate(output, 1))) ||
        (most != NULL && !service_add(step, "mostOutput", cJSON_Duplicate(most, 1)))) {
        cJSON_Delete(step);
        return NULL;
    }
    return step;
}

static void remove_header(cJSON *headers, const char *name) {
    cJSON *entry = headers->child;
    while (entry != NULL) {
        cJSON *next = entry->next;
        if (ascii_equals_ignoring_case(entry->string, name)) {
            cJSON_Delete(cJSON_DetachItemViaPointer(headers, entry));
        }
        entry = next;
    }
}

/** @implNote Rounded up to the header's whole seconds, so a client never comes back before the wait is over. */
static int set_retry_after(cJSON *headers, double milliseconds) {
    char *seconds = routing_formatted("%.0f", ceil(milliseconds / 1000));
    remove_header(headers, RETRY_AFTER);
    int set = seconds != NULL && cJSON_AddStringToObject(headers, RETRY_AFTER, seconds) != NULL;
    spisor_memory_release(seconds);
    return set;
}

static cJSON *failure_headers(const cJSON *failure) {
    const cJSON *wait = cJSON_GetObjectItemCaseSensitive(failure, "retryAfterMilliseconds");
    cJSON *headers = routing_end_to_end_headers(cJSON_GetObjectItemCaseSensitive(failure, "headers"), 1);
    if (headers != NULL && wait != NULL && wait->valuedouble > 0 && !set_retry_after(headers, wait->valuedouble)) {
        cJSON_Delete(headers);
        return NULL;
    }
    return headers;
}

cJSON *routing_provider_failure_step(const cJSON *failure) {
    double status = cJSON_GetObjectItemCaseSensitive(failure, "status")->valuedouble;
    cJSON *reply = routing_kind_step("providerFailure");
    if (reply == NULL || cJSON_AddNumberToObject(reply, "status", status) == NULL ||
        !service_add(reply, "headers", failure_headers(failure))) {
        cJSON_Delete(reply);
        return NULL;
    }
    return step_carrying("reply", "reply", reply);
}

/** {headers, resetAt?}, the shape a rate-limited reply and the walk both carry. */
static cJSON *limited_json(const cJSON *headers, double reset_at) {
    cJSON *limited = service_wrap("headers", cJSON_Duplicate(headers, 1));
    if (limited == NULL || (reset_at > 0 && cJSON_AddNumberToObject(limited, "resetAt", reset_at) == NULL)) {
        cJSON_Delete(limited);
        return NULL;
    }
    return limited;
}

cJSON *routing_rate_limited_step(const step_walk *walk) {
    cJSON *reply = limited_json(walk->limited_headers, walk->limited_reset_at);
    if (reply == NULL || cJSON_AddStringToObject(reply, "kind", "rateLimited") == NULL) {
        cJSON_Delete(reply);
        return NULL;
    }
    return step_carrying("reply", "reply", reply);
}

/** Adds what the walk knows of its entry's accounts; 0 when memory runs out. */
static int add_accounts(cJSON *json, const step_walk *walk) {
    return cJSON_AddNumberToObject(json, "accountIndex", walk->account_index) != NULL &&
           cJSON_AddBoolToObject(json, "hasWaited", walk->has_waited) != NULL &&
           cJSON_AddBoolToObject(json, "isWaiting", walk->is_waiting) != NULL &&
           (walk->entry_limited_headers == NULL ||
            service_add(json, "entryLimited", limited_json(walk->entry_limited_headers, walk->entry_limited_reset_at))) &&
           (walk->picked_account == NULL || cJSON_AddStringToObject(json, "pickedAccount", walk->picked_account) != NULL) &&
           (walk->accounts == NULL || service_add(json, "accounts", cJSON_Duplicate(walk->accounts, 1))) &&
           (walk->failed == NULL || service_add(json, "failed", cJSON_Duplicate(walk->failed, 1)));
}

static cJSON *walk_json(const step_walk *walk) {
    cJSON *json = cJSON_CreateObject();
    if (json == NULL || cJSON_AddStringToObject(json, "requested", walk->requested) == NULL ||
        !service_add(json, "chain", cJSON_Duplicate(walk->chain, 1)) ||
        cJSON_AddNumberToObject(json, "index", walk->index) == NULL ||
        cJSON_AddBoolToObject(json, "isOwnModel", walk->is_own_model) == NULL ||
        cJSON_AddBoolToObject(json, "isCount", walk->is_count) == NULL ||
        cJSON_AddBoolToObject(json, "isRefreshed", walk->is_refreshed) == NULL ||
        cJSON_AddStringToObject(json, "interfaceCommand", walk->interface_command) == NULL ||
        cJSON_AddBoolToObject(json, "isSlotName", walk->is_slot_name) == NULL ||
        cJSON_AddBoolToObject(json, "lacksLogin", walk->lacks_login) == NULL ||
        cJSON_AddBoolToObject(json, "hasFailed", walk->has_failed) == NULL ||
        !service_add(json, "asked", cJSON_Duplicate(walk->asked, 1)) ||
        (walk->gone != NULL && !service_add(json, "gone", cJSON_Duplicate(walk->gone, 1))) ||
        (walk->failure != NULL && cJSON_AddStringToObject(json, "failure", walk->failure) == NULL) ||
        (walk->served_before != NULL && !service_add(json, "servedBefore", cJSON_Duplicate(walk->served_before, 1))) ||
        cJSON_AddBoolToObject(json, "isRecordUnread", walk->is_record_unread) == NULL ||
        cJSON_AddBoolToObject(json, "isPlain", walk->is_plain) == NULL ||
        cJSON_AddBoolToObject(json, "isServerKept", walk->is_server_kept) == NULL ||
        !add_accounts(json, walk) ||
        (walk->limited_headers != NULL && !service_add(json, "limited", limited_json(walk->limited_headers, walk->limited_reset_at)))) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

/**
 * Has a reply tell the client not to repeat the request; 0 when memory runs out.
 *
 * @implNote Repeated by itself, a prompt that was meant for a provider would arrive as one that nothing is chosen for.
 */
static int forbid_repeating(cJSON *step) {
    cJSON *reply = cJSON_GetObjectItemCaseSensitive(step, "reply");
    if (reply == NULL) {
        return 1;
    }
    cJSON *headers = cJSON_GetObjectItemCaseSensitive(reply, "headers");
    if (headers == NULL) {
        headers = cJSON_AddObjectToObject(reply, "headers");
    }
    if (headers == NULL) {
        return 0;
    }
    remove_header(headers, SHOULD_RETRY);
    return cJSON_AddStringToObject(headers, SHOULD_RETRY, "false") != NULL;
}

cJSON *routing_answer_of(step_walk *walk, cJSON *step, int expects_report) {
    if (walk->is_choice_gone && !forbid_repeating(step)) {
        cJSON_Delete(step);
        step = NULL;
    }
    cJSON *answer = service_wrap("step", step);
    cJSON *log = walk->log;
    cJSON *notices = walk->notices;
    walk->log = NULL;
    walk->notices = NULL;
    if (answer == NULL) {
        cJSON_Delete(log);
        cJSON_Delete(notices);
        return NULL;
    }
    if (!service_add(answer, "log", log)) {
        cJSON_Delete(notices);
        cJSON_Delete(answer);
        return NULL;
    }
    if (!service_add(answer, "notices", notices) ||
        (walk->rest_until > 0 && cJSON_AddNumberToObject(answer, "restUntil", walk->rest_until) == NULL) ||
        (walk->is_login_refused && cJSON_AddTrueToObject(answer, "isLoginRefused") == NULL) ||
        (expects_report && walk->is_standing_in && cJSON_AddTrueToObject(answer, "isStandingIn") == NULL) ||
        (expects_report && !service_add(answer, "walk", walk_json(walk)))) {
        cJSON_Delete(answer);
        return NULL;
    }
    return answer;
}

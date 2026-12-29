#include "routing_step.h"

#include "spisor/allocation.h"

#include <stdlib.h>
#include <string.h>

#include "model_id.h"
#include "routing_held.h"
#include "routing_next_account.h"
#include "routing_outcome.h"
#include "routing_own_service.h"
#include "routing_resolve.h"
#include "routing_plan.h"
#include "routing_session.h"
#include "routing_step_answer.h"
#include "routing_step_output.h"
#include "routing_unsure.h"
#include "told_line.h"

#define LONGEST_WAIT_MILLISECONDS 5000
#define BAD_REQUEST 400
#define BAD_GATEWAY 502
#define SERVICE_UNAVAILABLE 503
#define SERVER_FAULT 500
#define FORBIDDEN 403
#define GONE 410
#define NO_MESSAGE "no message given"

typedef spisor_status (*report_reader)(step_walk *walk, const cJSON *providers, const cJSON *report,
                                       service_reply *reply);

typedef struct report_reading {
    const char *kind;
    report_reader read;
} report_reading;

static const char *what_follows(const step_walk *walk) {
    return walk->index == cJSON_GetArraySize(walk->chain) - 1 ? "and no chain entry is left to serve"
                                                               : "so the next chain entry serves";
}

/** @implNote No provider's contract counts tokens, so the caller estimates them and no prompt leaves for a count. */
static cJSON *estimated(step_walk *walk) {
    if (!routing_walk_log(walk, "info", "the tokens of a request for %s are estimated here, since no provider counts them",
                          routing_walk_asked_for(walk))) {
        return NULL;
    }
    return routing_answer_of(walk, routing_kind_step("estimateTokens"), 0);
}

/** Ends a request whose last target the host could not ask, which only the user can change. */
static cJSON *refuse_unasked(step_walk *walk) {
    char *other = routing_other_model(walk);
    char *message = other == NULL ? NULL
                                  : routing_formatted("%s, so nothing serves %s: %s, then " ROUTING_SEND_AGAIN, walk->unasked,
                                                      routing_walk_asked_for(walk), other);
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(other);
    spisor_memory_release(message);
    return routing_answer_of(walk, step, 0);
}

static cJSON *exhausted(step_walk *walk) {
    if (walk->is_count) {
        return estimated(walk);
    }
    if (walk->unasked != NULL && !walk->has_failed && walk->limited_headers == NULL) {
        return refuse_unasked(walk);
    }
    if (walk->limited_headers != NULL) {
        if (!routing_walk_notice(walk, "rate_limited",
                                 "A rate limit stopped %s and no other model could serve it, so the request is "
                                 "refused until the limit resets.",
                                 routing_walk_asked_for(walk))) {
            return NULL;
        }
        return routing_answer_of(walk, routing_rate_limited_step(walk), 0);
    }
    char *message =
        routing_formatted("no chain entry could serve the request: %s", walk->failure == NULL ? "" : walk->failure);
    cJSON *step = message == NULL ? NULL : routing_reply_step("proxyError", BAD_GATEWAY, message);
    spisor_memory_release(message);
    return routing_answer_of(walk, step, 0);
}

/** Why the entry is not asked, to free; NULL when memory runs out. */
static char *missing_reason(const step_walk *walk, const cJSON *providers, int index) {
    const char *provider = routing_walk_provider(walk, index);
    const char *model = routing_walk_model(walk, index);
    return routing_walk_is_unlisted(walk, providers, index)
               ? routing_formatted("%s does not offer %s, which is chosen for %s", provider, model, routing_walk_asked_for(walk))
               : routing_formatted("no running plugin provides %s, which routing chose to serve %s", provider, model);
}

static int skip_missing(step_walk *walk, const cJSON *providers, int index) {
    char *reason = missing_reason(walk, providers, index);
    int skipped = reason != NULL && routing_walk_remember_unasked(walk, reason) && routing_walk_log(walk, "warn", "%s", reason);
    spisor_memory_release(reason);
    return skipped;
}

/** Whether the application's own service can answer the request at all. */
static int does_own_serve(const step_walk *walk) {
    return routing_own_has_login(walk->own) && walk->is_own_model;
}

/** Whether the provider of one of the chain's entries from `from` on runs and offers its model. */
static int does_any_run(const step_walk *walk, const cJSON *providers, int from) {
    for (int index = from; index < cJSON_GetArraySize(walk->chain); index++) {
        if (!routing_walk_was_asked(walk, index) && routing_walk_is_offered(walk, providers, index)) {
            return 1;
        }
    }
    return 0;
}

/**
 * Whether the window was opened before the login was chosen, so that a new one can use it.
 *
 * @implNote Such a window has no login of its own, or asks by a slot's name for what is one of the application's own models.
 */
static int is_window_without_login(const step_walk *walk) {
    return walk->own != NULL && (!routing_own_has_login(walk->own) || (!walk->is_own_model && walk->is_slot_name));
}

/** Why the own login cannot serve the request, for a sentence's end. */
static const char *own_fault(const step_walk *walk) {
    if (walk->own == NULL) {
        return "this application cannot use that login";
    }
    return is_window_without_login(walk) ? "this window was opened without it"
                                         : "it answers only the application's own models, and this is none";
}

static int skip_own(step_walk *walk) {
    const char *fault = own_fault(walk);
    char *reason = routing_formatted("your own login was passed over, as %s", fault);
    walk->lacks_login = is_window_without_login(walk);
    int skipped = reason != NULL && routing_walk_remember_unasked(walk, reason) && routing_walk_log(walk, "warn", "your own login was passed over for %s: %s",
                                                    routing_walk_asked_for(walk), fault);
    spisor_memory_release(reason);
    return skipped;
}

/** Passes over the own login while its service is limited, which it is `until`; 0 when memory runs out. */
static int rest_own(step_walk *walk, double until) {
    static const cJSON no_headers = {.type = cJSON_Object};
    routing_walk_remember_limit(walk, &no_headers, until);
    return routing_walk_log(walk, "info", "your own login is still limited, so the next chain entry serves %s",
                            routing_walk_asked_for(walk));
}

/** Tells the user, whom nothing else tells, that the login they chose needs a new window, and who answers in this one. */
static int announce_missing_login(step_walk *walk) {
    return routing_walk_notice(walk, "login_missing", TOLD_WINDOW_START "%s" TOLD_WINDOW_MIDDLE "%s" TOLD_WINDOW_END,
                               routing_own_login_name(walk->own), routing_walk_model(walk, walk->index));
}

/**
 * Tells that the chain's first entry answers a model another provider served before, once.
 *
 * @implNote A model goes to the one provider that offers it, so once that one left and another came, a conversation goes on
 * at another vendor.
 */
static int announce_change(step_walk *walk) {
    const char *now = routing_walk_provider(walk, 0);
    const char *before = routing_held_before(walk);
    int is_told = before == NULL ||
                  (routing_walk_log(walk, "info", "%s serves %s, which %s served before", now, routing_walk_asked_for(walk), before) &&
                   routing_walk_notice(walk, "provider_changed", TOLD_CHANGED_START "%s answers %s now, which %s answered before." TOLD_CHANGED_END,
                                       now, routing_walk_asked_for(walk), before));
    walk->served_before = NULL;
    return is_told;
}

/** Whether the entry about to be called is the only one that can answer, so that whose answer it will be is known before. */
static int is_answer_foreseen(const step_walk *walk) {
    return cJSON_GetArraySize(walk->chain) == 1;
}

static cJSON *call_entry(step_walk *walk, int index) {
    walk->index = index;
    routing_walk_leave_accounts(walk);
    if (!routing_walk_note_asked(walk, index) || (is_answer_foreseen(walk) && !announce_change(walk)) ||
        (walk->lacks_login && !walk->is_count && !announce_missing_login(walk))) {
        return NULL;
    }
    if (routing_walk_is_own(walk, index)) {
        return routing_answer_of(walk, routing_kind_step("callOwnService"), 1);
    }
    return walk->is_count ? estimated(walk) : routing_answer_of(walk, routing_call_provider_step(walk), 1);
}

/** Whether the entry is to be called; the own login rests only while another entry can answer in its place. */
static int is_callable(const step_walk *walk, const cJSON *providers, int index) {
    if (!routing_walk_is_own(walk, index)) {
        return routing_walk_is_offered(walk, providers, index);
    }
    return does_own_serve(walk) && (routing_own_rest(walk->own) == 0 || !does_any_run(walk, providers, index + 1));
}

static int pass_over(step_walk *walk, const cJSON *providers, int index) {
    if (!routing_walk_is_own(walk, index)) {
        walk->is_standing_in = 1;
        return skip_missing(walk, providers, index);
    }
    return does_own_serve(walk) ? rest_own(walk, routing_own_rest(walk->own)) : skip_own(walk);
}

/** Calls the first entry from `from` on that can answer; every entry before it is logged and skipped. */
static cJSON *next_entry(step_walk *walk, const cJSON *providers, int from) {
    int size = cJSON_GetArraySize(walk->chain);
    for (int index = from; index < size; index++) {
        if (routing_walk_was_asked(walk, index)) {
            continue;
        }
        if (is_callable(walk, providers, index)) {
            return call_entry(walk, index);
        }
        if (!pass_over(walk, providers, index)) {
            return NULL;
        }
    }
    return exhausted(walk);
}

/** What a fallback notice says the first entry could not serve: `the request` when that names the entry's model. */
static const char *fallen_from(const step_walk *walk) {
    return routing_walk_is_asked_for(walk, 0) ? "the request" : routing_walk_asked_for(walk);
}

/** @implNote Names each entry's provider too, since a chain may name one model at two providers. */
static int announce_fallback(step_walk *walk) {
    const char *first = routing_walk_model(walk, 0);
    char *fallen = routing_walk_target(walk, 0);
    char *serving = routing_walk_target(walk, walk->index);
    int announced =
        fallen != NULL && serving != NULL &&
        routing_walk_log(walk, "warn", "%s served %s in place of %s",
                         routing_walk_is_own(walk, walk->index) ? serving : routing_walk_model(walk, walk->index),
                         walk->requested, routing_walk_is_own(walk, 0) ? fallen : first) &&
        routing_walk_notice(walk, "fallback", "%s could not serve %s, so %s answered in its place.", fallen,
                            fallen_from(walk), serving);
    spisor_memory_release(serving);
    spisor_memory_release(fallen);
    return announced;
}

/** Logs which account answered, as nothing else tells the user whose limit a request used up. */
static int log_account(step_walk *walk, const cJSON *report) {
    const char *account = routing_reported_account(report);
    return account == NULL || routing_walk_log(walk, "info", "%s served %s on its account %s",
                                               routing_walk_provider(walk, walk->index), routing_walk_asked_for(walk), account);
}

/** @implNote A fallback serving is always logged: the user asked for one model and is answered by another. */
static cJSON *served(step_walk *walk, const cJSON *report, cJSON *step) {
    if (!(walk->index > 0 ? announce_fallback(walk) : announce_change(walk)) || !log_account(walk, report)) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_held_learned(walk, report, routing_answer_of(walk, step, 0));
}

static spisor_status read_served(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    (void)providers;
    return service_answer(served(walk, report, routing_kind_step("done")), reply);
}

static const char *message_of(const cJSON *report) {
    const cJSON *message = cJSON_GetObjectItemCaseSensitive(report, "message");
    return message == NULL ? NO_MESSAGE : message->valuestring;
}

static spisor_status read_thrown(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    const char *message = message_of(report);
    cJSON *answer = NULL;
    if (routing_walk_remember_failure(walk, routing_formatted("%s", message)) &&
        routing_walk_log(walk, "warn", "%s failed %s, %s %s: %s",
                         routing_walk_provider(walk, walk->index),
                         routing_walk_model(walk, walk->index), what_follows(walk), walk->requested,
                         message)) {
        answer = next_entry(walk, providers, walk->index + 1);
    }
    return service_answer(answer, reply);
}

/** Goes on past a target the host did not ask, for the reason it gives. */
static spisor_status read_unasked(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    cJSON *answer = NULL;
    walk->unasked = message_of(report);
    if (routing_walk_remember_unasked(walk, walk->unasked) &&
        routing_walk_log(walk, "warn", "%s was not asked for %s, %s %s: %s", routing_walk_provider(walk, walk->index),
                         routing_walk_model(walk, walk->index), what_follows(walk), walk->requested, walk->unasked)) {
        answer = next_entry(walk, providers, walk->index + 1);
    }
    return service_answer(answer, reply);
}

static cJSON *stream_failed_before_bytes(step_walk *walk, const cJSON *providers, const char *message) {
    if (!routing_walk_remember_failure(walk, routing_formatted("%s", message)) ||
        !routing_walk_log(walk, "warn", "the stream of %s failed on its first event, %s %s: %s",
                          routing_walk_model(walk, walk->index), what_follows(walk), walk->requested,
                          message)) {
        return NULL;
    }
    return next_entry(walk, providers, walk->index + 1);
}

static cJSON *stream_failed_after_bytes(step_walk *walk, const cJSON *report, const char *message) {
    if (!routing_walk_log(walk, "warn", "a stream failed after its first event: %s", message)) {
        return NULL;
    }
    return served(walk, report, routing_end_stream_step(message));
}

static spisor_status read_stream_failed(step_walk *walk, const cJSON *providers, const cJSON *report,
                                        service_reply *reply) {
    const char *message = message_of(report);
    cJSON *answer = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(report, "afterBytes"))
                        ? stream_failed_after_bytes(walk, report, message)
                        : stream_failed_before_bytes(walk, providers, message);
    return service_answer(answer, reply);
}

static void remember_entry_limit(step_walk *walk, const cJSON *headers, const cJSON *outcome) {
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(outcome, "resetAt");
    routing_walk_remember_entry_limit(walk, headers, reset_at == NULL ? 0 : reset_at->valuedouble);
}

static cJSON *fall_from_limited(step_walk *walk, const cJSON *providers) {
    routing_walk_remember_limit(walk, walk->entry_limited_headers, walk->entry_limited_reset_at);
    if (!routing_walk_log(walk, "warn", "%s is rate limited, %s %s",
                          routing_walk_model(walk, walk->index), what_follows(walk), walk->requested)) {
        return NULL;
    }
    return next_entry(walk, providers, walk->index + 1);
}

/** Goes on past the own service, which answered the report's status; NULL when memory runs out. */
static cJSON *fall_from_own(step_walk *walk, const cJSON *providers, const cJSON *report, int is_limited) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    int is_told;
    if (is_limited) {
        routing_walk_remember_limit(walk, cJSON_GetObjectItemCaseSensitive(report, "headers"), walk->rest_until);
        is_told = routing_walk_log(walk, "warn", "your own login is limited, so the next chain entry serves %s", walk->requested);
    } else {
        is_told = routing_walk_remember_failure(
                      walk, routing_formatted("the application's own service answered %d", status)) &&
                  routing_walk_log(walk, "warn", "%s, so the next chain entry serves %s", walk->failure, walk->requested);
    }
    return is_told ? next_entry(walk, providers, walk->index + 1) : NULL;
}

/** Tells the user, whom nothing else tells, that the login they put in the chain is refused. */
static int announce_refusal(step_walk *walk) {
    return routing_walk_notice(walk, "login_refused",
                               TOLD_LOGIN_START "%s" TOLD_LOGIN_END,
                               cJSON_GetObjectItemCaseSensitive(walk->own, "signIn")->valuestring);
}

/** Whether another entry may answer in place of what the service answered with status. */
static int may_fall_over(const step_walk *walk, const cJSON *providers, int status) {
    return routing_own_gives_way(status) && does_any_run(walk, providers, walk->index + 1) &&
           (status != ROUTING_LOGIN_REFUSED || walk->is_count || routing_own_had_its_renewal(walk->own));
}

/** @implNote With nobody left to answer, the client is handed the service's own words, which it knows how to show. */
static cJSON *own_failed(step_walk *walk, const cJSON *providers, const cJSON *report, const cJSON *outcome) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(outcome, "resetAt");
    int is_limited = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(outcome, "rateLimited"));
    walk->rest_until = is_limited && !walk->is_count && reset_at != NULL ? reset_at->valuedouble : 0;
    walk->is_login_refused = status == ROUTING_LOGIN_REFUSED && !walk->is_count;
    if (may_fall_over(walk, providers, status)) {
        return walk->is_login_refused && !announce_refusal(walk) ? NULL : fall_from_own(walk, providers, report, is_limited);
    }
    if (walk->is_count && (routing_own_gives_way(status) || status >= SERVER_FAULT)) {
        return estimated(walk);
    }
    return routing_walk_log(walk, "warn", "the application's own service answered %d for %s, and its answer is handed on", status,
                            walk->requested)
               ? routing_answer_of(walk, routing_kind_step("answerOwnService"), 0)
               : NULL;
}

static int does_any_follow(const step_walk *walk, const cJSON *providers) {
    for (int index = walk->index + 1; index < cJSON_GetArraySize(walk->chain); index++) {
        if (!routing_walk_was_asked(walk, index) && is_callable(walk, providers, index)) {
            return 1;
        }
    }
    return 0;
}

/** @implNote Not at a 403, which refuses the request: a provider whose vendor names the key there answers 401 for it. */
static int is_key_refused(int status) {
    return status == ROUTING_LOGIN_REFUSED;
}

/**
 * Whether the provider refused an account the walk asked for without naming it.
 *
 * @implNote It then went by its own notes, as for an account that was removed, so its key may well be right.
 */
static int is_unnamed(const step_walk *walk, const cJSON *report) {
    return routing_failed_account(walk) != NULL && routing_reported_account(report) == NULL;
}

/** Tells the user, whom nothing else tells once another model answers, that a key they gave is refused. */
static int announce_refused_key(step_walk *walk, const char *account) {
    const char *model = routing_walk_model(walk, walk->index);
    return account == NULL ? routing_walk_notice(walk, "key_refused", TOLD_KEY_START "%s" TOLD_KEY_END, model)
                           : routing_walk_notice(walk, "key_refused", TOLD_KEY_START "%s (account %s)" TOLD_KEY_END, model, account);
}

/**
 * Ends the request that a provider's 401 or 403 leaves to nobody, `message` freed, NULL when memory ran out.
 *
 * @implNote Never with the provider's 401 or 403: an application that sent a login of its own takes that one for refused, and
 * renews it and asks the user to sign in again over another vendor's key.
 */
static cJSON *refuse_unanswered(step_walk *walk, int status, char *message) {
    int is_logged = message != NULL && routing_walk_log(walk, "warn", "%s answered %d for %s, and nobody is left to serve %s",
                                                        routing_walk_provider(walk, walk->index), status,
                                                        routing_walk_model(walk, walk->index), walk->requested);
    cJSON *step = is_logged ? routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message) : NULL;
    spisor_memory_release(message);
    return routing_answer_of(walk, step, 0);
}

static cJSON *refuse_for_key(step_walk *walk, const cJSON *report) {
    const char *provider = routing_walk_provider(walk, walk->index);
    const char *model = routing_walk_model(walk, walk->index);
    char *message = is_unnamed(walk, report)
                        ? routing_formatted("%s answered %d for %s, as its account %s cannot be used, and nothing serves %s: check its "
                                            "accounts in the interface, which %s opens, then " ROUTING_SEND_AGAIN,
                                            provider, ROUTING_LOGIN_REFUSED, model, routing_failed_account(walk), walk->requested,
                                            walk->interface_command)
                        : routing_formatted("%s answered %d for %s, so its key is refused and nothing serves %s: set a new key in "
                                            "the interface, which %s opens, then " ROUTING_SEND_AGAIN,
                                            provider, ROUTING_LOGIN_REFUSED, model, walk->requested, walk->interface_command);
    return refuse_unanswered(walk, ROUTING_LOGIN_REFUSED, message);
}

/** Ends the request that a provider refused itself and nobody else serves, in the vendor's words when it gave any. */
static cJSON *refuse_for_request(step_walk *walk, const cJSON *report) {
    const char *reason = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(report, "reason"));
    char *other = walk->is_picked ? routing_other_model(walk)
                                  : routing_formatted("map the model to another target in the interface, which %s opens",
                                                      walk->interface_command);
    char *message = other == NULL
                        ? NULL
                        : routing_formatted("%s refused the request for %s with %d and nothing else serves %s: %s, then " ROUTING_SEND_AGAIN
                                            "%s%s",
                                            routing_walk_provider(walk, walk->index), routing_walk_model(walk, walk->index), FORBIDDEN,
                                            walk->requested, other, reason == NULL ? "" : ". It said: ", reason == NULL ? "" : reason);
    spisor_memory_release(other);
    return refuse_unanswered(walk, FORBIDDEN, message);
}

/** Whether a later entry may answer for a provider that answered `status`; one that no longer offers the model never will. */
static int gives_way(int status) {
    return routing_own_gives_way(status) || status == GONE;
}

static cJSON *fall_from_provider(step_walk *walk, const cJSON *providers, const cJSON *report) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    char *failure = routing_formatted("%s answered %d", routing_walk_provider(walk, walk->index), status);
    if (!routing_walk_remember_failure(walk, failure) ||
        !routing_walk_log(walk, "warn", "%s for %s, so the next chain entry serves %s", walk->failure,
                          routing_walk_model(walk, walk->index), walk->requested) ||
        (is_key_refused(status) && !is_unnamed(walk, report) && !announce_refused_key(walk, routing_failed_account(walk)))) {
        return NULL;
    }
    return next_entry(walk, providers, walk->index + 1);
}

/** Tells of a refused key that the limit of another account would hide; 0 when memory runs out. */
static int tell_of_last_account(step_walk *walk, const cJSON *providers, const cJSON *report) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    if (!is_key_refused(status)) {
        return 1;
    }
    return routing_walk_log(walk, "warn", "%s's account %s answered %d for %s", routing_walk_provider(walk, walk->index),
                            routing_failed_account(walk), status, routing_walk_model(walk, walk->index)) &&
           (is_unnamed(walk, report) || !does_any_follow(walk, providers) || announce_refused_key(walk, routing_failed_account(walk)));
}

/**
 * Goes on once no account of the entry's provider is left, `report` how the last one asked went.
 *
 * @implNote What the request itself is at fault for would fail anywhere, and with nobody left the provider's own words say
 * most. One that no longer offers the model leaves the user's map to be read over what is offered now. An entry with a limited
 * account counts as limited when the last one asked failed for itself too, since the limit ends by itself; a vendor that is
 * down for a moment is no limit of hours.
 */
static cJSON *entry_failed(step_walk *walk, const cJSON *providers, const cJSON *report) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    walk->failed = NULL;
    if (walk->entry_limited_headers != NULL && routing_is_account_fault(status)) {
        return tell_of_last_account(walk, providers, report) ? fall_from_limited(walk, providers) : NULL;
    }
    if (gives_way(status) && does_any_follow(walk, providers)) {
        return fall_from_provider(walk, providers, report);
    }
    if (is_key_refused(status)) {
        return refuse_for_key(walk, report);
    }
    if (status == FORBIDDEN) {
        return refuse_for_request(walk, report);
    }
    if (status == GONE && !walk->is_refreshed) {
        walk->gone = report;
        return routing_answer_of(walk, routing_kind_step("refreshModels"), 1);
    }
    return routing_answer_of(walk, routing_provider_failure_step(report), 0);
}

/**
 * Calls the account the walk moved to, logging what `failed`, the report of the one before, says.
 *
 * @implNote A key is told as refused only where the provider names its account, since one that was removed is refused unnamed.
 */
static cJSON *call_next_account(step_walk *walk, const char *failed_one, const cJSON *failed) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(failed, "status")->valuedouble;
    int is_told = is_key_refused(status) && routing_reported_account(failed) != NULL;
    walk->failed = NULL;
    return routing_walk_log(walk, "warn", "%s's account %s answered %d for %s, so its account %s is asked",
                            routing_walk_provider(walk, walk->index), failed_one, status,
                            routing_walk_model(walk, walk->index), routing_walk_account(walk)) &&
                   (!is_told || announce_refused_key(walk, failed_one))
               ? routing_answer_of(walk, routing_call_provider_step(walk), 1)
               : NULL;
}

/** How long to wait before the entry is asked again rather than another account or model, 0 for not at all. */
static double short_wait(const step_walk *walk, const cJSON *report, const cJSON *outcome) {
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(outcome, "resetAt");
    int may_wait = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(outcome, "rateLimited")) && !walk->has_waited &&
                   !walk->is_taken_out && reset_at != NULL;
    double wait = may_wait ? reset_at->valuedouble - cJSON_GetObjectItemCaseSensitive(report, "now")->valuedouble : 0;
    return wait > 0 && wait <= LONGEST_WAIT_MILLISECONDS ? wait : 0;
}

/**
 * Has the host wait until the entry's limit is over.
 *
 * @implNote Any other account or model has the whole conversation to read anew, which costs the user more than the moment.
 */
static cJSON *wait_out(step_walk *walk, const char *account, double wait) {
    walk->has_waited = 1;
    walk->is_waiting = 1;
    walk->picked_account = walk->accounts == NULL ? account : walk->picked_account;
    const char *provider = routing_walk_provider(walk, walk->index);
    const char *model = routing_walk_model(walk, walk->index);
    int is_logged = routing_walk_remember_failure(walk, routing_formatted("%s limited %s", provider, model)) &&
                    routing_walk_log(walk, "info", "%s limits %s for %.0f ms, which is waited out", provider, model, wait);
    cJSON *step = is_logged ? routing_kind_step("wait") : NULL;
    if (step != NULL && cJSON_AddNumberToObject(step, "wait", wait) == NULL) {
        cJSON_Delete(step);
        step = NULL;
    }
    return routing_answer_of(walk, step, 1);
}

/** Asks the entry again on the account whose limit was waited out, unless the user took it out or switched it off meanwhile. */
static spisor_status read_waited(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    (void)report;
    return service_answer(!walk->is_taken_out && is_callable(walk, providers, walk->index)
                              ? routing_answer_of(walk, routing_call_provider_step(walk), 1)
                              : next_entry(walk, providers, walk->index + 1),
                          reply);
}

/**
 * The account the failure happened on, NULL for one nobody can tell.
 *
 * @implNote A provider that refuses an account from its own notes, or no longer has it, may not name it, though the walk asked
 * for it by name after a wait.
 */
static const char *account_at_fault(const step_walk *walk, const cJSON *report) {
    const char *reported = walk->accounts == NULL ? routing_reported_account(report) : NULL;
    return reported == NULL ? routing_failed_account(walk) : reported;
}

static cJSON *provider_failed(step_walk *walk, const cJSON *providers, const cJSON *report, const cJSON *outcome) {
    int status = (int)cJSON_GetObjectItemCaseSensitive(report, "status")->valuedouble;
    const char *asked = account_at_fault(walk, report);
    double wait = short_wait(walk, report, outcome);
    if (wait > 0) {
        return wait_out(walk, asked, wait);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(outcome, "rateLimited"))) {
        remember_entry_limit(walk, cJSON_GetObjectItemCaseSensitive(report, "headers"), outcome);
    }
    if (asked == NULL || walk->is_taken_out || !routing_is_account_fault(status)) {
        return entry_failed(walk, providers, report);
    }
    if (walk->accounts == NULL) {
        walk->picked_account = asked;
        walk->failed = report;
        return routing_answer_of(walk, routing_list_accounts_step(walk), 1);
    }
    return routing_walk_next_account(walk) ? call_next_account(walk, asked, report) : entry_failed(walk, providers, report);
}

static spisor_status read_accounts(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    const cJSON *failed = walk->failed;
    routing_walk_take_accounts(walk, cJSON_GetObjectItemCaseSensitive(report, "accounts"));
    return service_answer(!walk->is_taken_out && routing_walk_next_account(walk) ? call_next_account(walk, walk->picked_account, failed)
                                                          : entry_failed(walk, providers, failed),
                          reply);
}

static spisor_status read_failure(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    cJSON *outcome = routing_outcome_of(report);
    if (outcome == NULL) {
        return service_out_of_memory(reply);
    }
    cJSON *answer = routing_walk_is_own(walk, walk->index) ? own_failed(walk, providers, report, outcome)
                                                           : provider_failed(walk, providers, report, outcome);
    cJSON_Delete(outcome);
    return service_answer(answer, reply);
}

static const report_reading report_readings[] = {
    {"response", read_served},
    {"streamed", read_served},
    {"streamFailed", read_stream_failed},
    {"thrown", read_thrown},
    {"failure", read_failure},
    {"unasked", read_unasked},
    {"accounts", read_accounts},
    {"waited", read_waited},
};

static report_reader reader_for(const char *kind) {
    for (size_t index = 0; index < sizeof(report_readings) / sizeof(report_readings[0]); index++) {
        if (strcmp(report_readings[index].kind, kind) == 0) {
            return report_readings[index].read;
        }
    }
    return NULL;
}

/** What the model resolves to, NULL with *status answered when it cannot be told. */
static cJSON *resolved(const service_call *call, const char *model, service_reply *reply, spisor_status *status) {
    routing_profile profile;
    routing_refusal refusal = {0, "", NULL};
    if (!routing_read_profile(cJSON_GetObjectItemCaseSensitive(call->argument, "profile"), ROUTING_RESOLUTION_NEEDS,
                              &profile, reply, status)) {
        return NULL;
    }
    cJSON *resolution = routing_resolution(&profile, cJSON_GetObjectItemCaseSensitive(call->argument, "map"),
                                           cJSON_GetObjectItemCaseSensitive(call->argument, "models"),
                                           cJSON_GetObjectItemCaseSensitive(call->argument, "session"), model, &refusal);
    if (resolution == NULL) {
        *status = routing_answer_refusal(&refusal, reply);
    }
    return resolution;
}

/** Has every entry of the chain hold how much its model writes at most. */
static int take_outputs(cJSON *chain, const service_call *call, int maps_own_login) {
    return routing_chain_take_outputs(chain, cJSON_GetObjectItemCaseSensitive(call->argument, "models"),
                                      cJSON_GetObjectItemCaseSensitive(call->argument, "profile"), maps_own_login);
}

/** Whether the resolution goes to a provider that merely offers the model, which no slot of the user's holds. */
static int is_offered(const cJSON *resolution) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isOffered"));
}

static int holds_target(const cJSON *chain, const cJSON *target) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        if (routing_walk_is_same_target(entry, target)) {
            return 1;
        }
    }
    return 0;
}

static int is_same_chain(const cJSON *chain, const cJSON *other) {
    const cJSON *entry = chain->child;
    const cJSON *beside = other->child;
    while (entry != NULL && beside != NULL && routing_walk_is_same_target(entry, beside)) {
        entry = entry->next;
        beside = beside->next;
    }
    return entry == NULL && beside == NULL;
}

/** The entry last asked, then all of `chain`; to free, NULL when memory runs out. */
static cJSON *chain_after_the_asked(const step_walk *walk, const cJSON *chain) {
    cJSON *followed = cJSON_CreateArray();
    const cJSON *entry = cJSON_GetArrayItem(walk->chain, walk->index);
    int is_whole = followed != NULL && service_push(followed, cJSON_Duplicate(entry, 1));
    cJSON_ArrayForEach(entry, chain) {
        is_whole = is_whole && service_push(followed, cJSON_Duplicate(entry, 1));
    }
    if (!is_whole) {
        cJSON_Delete(followed);
        return NULL;
    }
    return followed;
}

/** Whether the user chose no model, or that cannot be told, and the host can send to the own service of the application. */
static int is_left_to_own(const service_call *call, const routing_session *session) {
    return cJSON_HasObjectItem(call->argument, "own") && (session->is_unchosen || session->doubt != NULL || session->unreadable != NULL);
}

/**
 * Has the resolution lead nowhere but to the own login the walk is at, now that nothing is chosen, and the walk know when it
 * is at a provider instead; 0 when memory runs out.
 *
 * @implNote A request on its way to a provider was meant for it, so it never goes on to the own login because the user took
 * the choice back meanwhile.
 */
static int keep_what_was_asked(step_walk *walk, cJSON *resolution) {
    cJSON *chain = cJSON_CreateArray();
    walk->is_choice_gone = !routing_walk_is_own(walk, walk->index);
    if (chain == NULL || (!walk->is_choice_gone && !service_push(chain, routing_own_login(0)))) {
        cJSON_Delete(chain);
        return 0;
    }
    if (!cJSON_ReplaceItemInObjectCaseSensitive(resolution, "chain", chain)) {
        cJSON_Delete(chain);
        return 0;
    }
    return 1;
}

/**
 * Has the walk go on along the chain the map holds now, `*followed` keeping it: what the user took out of the map while a
 * target was asked gets nothing any more, and what they put in may be asked. A chain that is still the same is left as it is,
 * and so is that of an id another provider has come to offer since the request began, beside the one asked or after it left.
 */
static spisor_status follow_map(step_walk *walk, const service_call *call, cJSON **followed, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    routing_session session = routing_session_of(cJSON_GetObjectItemCaseSensitive(call->argument, "map"), NULL, NULL);
    cJSON *resolution = resolved(call, walk->requested, reply, &status);
    if (resolution != NULL && is_left_to_own(call, &session) && !keep_what_was_asked(walk, resolution)) {
        cJSON_Delete(resolution);
        return service_out_of_memory(reply);
    }
    if (resolution == NULL) {
        return status;
    }
    walk->is_picked = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isPicked"));
    if (cJSON_HasObjectItem(resolution, "either") || (walk->is_plain && is_offered(resolution))) {
        cJSON_Delete(resolution);
        return SPISOR_OK;
    }
    cJSON *chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
    if (!is_same_chain(walk->chain, chain)) {
        walk->is_taken_out = !holds_target(chain, cJSON_GetArrayItem(walk->chain, walk->index));
        *followed = take_outputs(chain, call, routing_session_maps_own_login(&session)) ? chain_after_the_asked(walk, chain) : NULL;
        status = *followed == NULL ? service_out_of_memory(reply) : SPISOR_OK;
        walk->chain = *followed;
        walk->index = 0;
        walk->lacks_login = 0;
    }
    cJSON_Delete(resolution);
    return status;
}

/** Ends the request with a refusal, `step` freed when it cannot be logged; NULL when memory ran out. */
static cJSON *refuse_logged(step_walk *walk, cJSON *step) {
    const cJSON *reply = cJSON_GetObjectItemCaseSensitive(step, "reply");
    if (step == NULL || !routing_walk_log(walk, "warn", "refused: %s", cJSON_GetObjectItemCaseSensitive(reply, "message")->valuestring)) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_answer_of(walk, step, 0);
}

/** Whether the report leaves the request to be answered by another target. */
static int is_left_open(const cJSON *report) {
    const char *kind = cJSON_GetObjectItemCaseSensitive(report, "kind")->valuestring;
    return strcmp(kind, "failure") == 0 || strcmp(kind, "thrown") == 0 || strcmp(kind, "unasked") == 0 ||
           strcmp(kind, "accounts") == 0 || strcmp(kind, "waited") == 0 ||
           (strcmp(kind, "streamFailed") == 0 && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(report, "afterBytes")));
}

/** Refuses a model whose chosen targets are gone, logging what the client is told. */
static cJSON *refuse_gone(step_walk *walk, const cJSON *providers) {
    return refuse_logged(walk, routing_not_offered_step(walk, providers));
}

/**
 * Goes on after the models were asked for anew: to a target not asked yet, else saying that the one that went is gone, or with
 * its own words while its provider lists it still.
 */
static spisor_status resume(step_walk *walk, const cJSON *providers, service_reply *reply) {
    walk->is_refreshed = 1;
    if (does_any_follow(walk, providers)) {
        return service_answer(next_entry(walk, providers, walk->index + 1), reply);
    }
    return service_answer(routing_walk_is_unlisted(walk, providers, walk->index)
                              ? refuse_gone(walk, providers)
                              : routing_answer_of(walk, routing_provider_failure_step(walk->gone), 0),
                          reply);
}

static spisor_status go_on(step_walk *walk, const service_call *call, const cJSON *providers, service_reply *reply) {
    const cJSON *report = cJSON_GetObjectItemCaseSensitive(call->argument, "report");
    cJSON *followed = NULL;
    walk->has_failed |= report != NULL && strcmp(cJSON_GetObjectItemCaseSensitive(report, "kind")->valuestring, "unasked") != 0;
    spisor_status status = report == NULL || is_left_open(report) ? follow_map(walk, call, &followed, reply) : SPISOR_OK;
    if (status == SPISOR_OK) {
        status = report == NULL ? resume(walk, providers, reply)
                                : reader_for(cJSON_GetObjectItemCaseSensitive(report, "kind")->valuestring)(walk, providers, report, reply);
    }
    cJSON_Delete(followed);
    return status;
}

static spisor_status continue_walk(const service_call *call, const cJSON *providers, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    step_walk walk = {0};
    const cJSON *handed_back = cJSON_GetObjectItemCaseSensitive(call->argument, "walk");
    walk.own = cJSON_GetObjectItemCaseSensitive(call->argument, "own");
    walk.models = cJSON_GetObjectItemCaseSensitive(call->argument, "models");
    walk.pick_model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(call->argument, "pickModel"));
    walk.takes_model_id = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "takesModelId"));
    if (!routing_walk_start(&walk) || !routing_walk_read(handed_back, &walk)) {
        status = service_out_of_memory(reply);
    } else {
        status = go_on(&walk, call, providers, reply);
    }
    routing_walk_discard(&walk);
    return status;
}

/** What to do about a model nobody offers, to free; NULL when memory runs out. */
static char *nobody_offers(const step_walk *walk) {
    if (!walk->is_picked) {
        return routing_formatted("no running provider offers a model for %s: choose one in the interface, which %s opens",
                                 routing_walk_asked_for(walk), walk->interface_command);
    }
    char *other = routing_other_model(walk);
    char *message = other == NULL ? NULL
                                  : routing_formatted("no running provider offers %s: %s, or sign in to a provider that offers it in "
                                                      "the interface, which %s opens",
                                                      walk->requested, other, walk->interface_command);
    spisor_memory_release(other);
    return message;
}

static cJSON *no_model_step(const step_walk *walk, const routing_session *session) {
    char *next = routing_plan_of_next(session->plan);
    char *wrong = nobody_offers(walk);
    char *message = next == NULL || wrong == NULL ? NULL : routing_formatted("%s, then " ROUTING_SEND_AGAIN "%s", wrong, next);
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(next);
    spisor_memory_release(wrong);
    spisor_memory_release(message);
    return step;
}

/**
 * Tells what stands in for a name of the application's own that the user chose nothing for.
 *
 * @implNote Of two providers that offer it the first stands in, so its name is told also where the model is the one asked for.
 */
static int raise_resolve_notice(step_walk *walk, const char *kind) {
    const char *asked_for = routing_walk_asked_for(walk);
    char *target = routing_walk_target(walk, 0);
    int is_raised = target != NULL &&
                    routing_walk_log(walk, "info", "%s serves %s, since the model map holds no choice for it", target, asked_for) &&
                    routing_walk_notice(walk, kind, "Routing picked %s to serve %s, since the model map holds no choice for it.",
                                        target, asked_for);
    spisor_memory_release(target);
    return is_raised;
}

static int raise_resolve_notices(step_walk *walk, const cJSON *notices) {
    const cJSON *notice = NULL;
    cJSON_ArrayForEach(notice, notices) {
        if (!raise_resolve_notice(walk, notice->valuestring)) {
            return 0;
        }
    }
    return 1;
}

/** Whether one of the walk's chain can answer it: a provider that runs and offers the model, or the own login. */
static int is_anybody_there(const step_walk *walk, const routing_session *session) {
    return does_any_run(walk, session->providers, 0) || (routing_holds_own_login(walk->chain) && does_own_serve(walk));
}

static int is_any_unlisted(const step_walk *walk, const cJSON *providers) {
    for (int index = 0; index < cJSON_GetArraySize(walk->chain); index++) {
        if (routing_walk_is_unlisted(walk, providers, index)) {
            return 1;
        }
    }
    return 0;
}

/** Whether a slot of the user's names the chain, not a provider that merely offers the model. */
static int is_users_choice(const step_walk *walk, const cJSON *resolution) {
    return routing_is_mapped(walk->chain) && !is_offered(resolution);
}

/**
 * @implNote A model nothing serves is asked for again once: a login after the last refresh offers models the snapshot
 * lacks, and a provider that has not answered may have by then. One that is served waits only for a provider an open
 * round still asks, and only when its answer may change by whom; a plain id also for one whose answer the last round missed.
 */
static int is_refresh_due(const step_walk *walk, const routing_session *session, int is_users_choice, int is_plain) {
    if (walk->is_refreshed) {
        return 0;
    }
    if (session->is_map_ahead) {
        return 1;
    }
    if (is_anybody_there(walk, session)) {
        return (session->is_asking || (is_plain && session->is_late)) && !routing_session_is_settled(session, walk, is_users_choice);
    }
    return session->is_unanswered || is_any_unlisted(walk, session->providers) ||
           (cJSON_GetArraySize(walk->chain) == 0 && cJSON_GetArraySize(session->providers) > 0);
}

static int is_operation(const service_call *call, const char *name) {
    const cJSON *request = cJSON_GetObjectItemCaseSensitive(call->argument, "request");
    const char *operation = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(request, "operation"));
    return operation != NULL && strcmp(operation, name) == 0;
}

/** Refuses the model naming the `absent` providers, logging what the client is told. */
static cJSON *refuse_unserved(step_walk *walk, const routing_session *session, const cJSON *absent,
                              const cJSON *wording) {
    return refuse_logged(walk, routing_unserved_step(session, walk, absent, wording));
}

/** Refuses a model that goes to the own login alone, which cannot answer it, saying what the user can do. */
static cJSON *refuse_own(step_walk *walk, const cJSON *wording) {
    char *place = routing_place_of_map(wording);
    const char *way_out = walk->own == NULL ? "" : "open a new window, or ";
    char *message = place == NULL ? NULL
                                  : routing_formatted("%s goes to your own login, but %s: %smap the model to another target in "
                                                      "%s, then " ROUTING_SEND_AGAIN,
                                                      routing_walk_asked_for(walk), own_fault(walk), way_out, place);
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    int is_logged = step != NULL && routing_walk_log(walk, "warn", "refused: %s", message);
    spisor_memory_release(message);
    spisor_memory_release(place);
    if (!is_logged) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_answer_of(walk, step, 0);
}

/** Whether the model is unserved because every chosen target is gone, which no provider still to come or to answer may mend. */
static int are_targets_gone(const step_walk *walk, const routing_session *session, const cJSON *absent) {
    return absent->child == NULL && is_any_unlisted(walk, session->providers) && (!session->is_unanswered || session->is_silent) &&
           !routing_plan_awaits(session->plan, routing_session_saw_any(session));
}

/**
 * Refuses a model whose chosen targets are gone, or whose provider the user switched off.
 *
 * @implNote Another plugin of the name may run while the one that offers the model is off.
 */
static cJSON *refuse_choice(step_walk *walk, const routing_session *session, const cJSON *wording) {
    cJSON *names = routing_unlisted_providers(walk, session->providers);
    cJSON *answer = names == NULL                                      ? NULL
                    : routing_plan_switched_off(session->plan, names) ? refuse_unserved(walk, session, names, wording)
                                                                       : refuse_gone(walk, session->providers);
    cJSON_Delete(names);
    return answer;
}

/** Answers a model no running provider serves, once a refresh is not due or was no help. */
static cJSON *unserved(step_walk *walk, const routing_session *session, const cJSON *notices, const cJSON *wording) {
    if (session->plan == NULL) {
        return routing_answer_of(walk, routing_kind_step("askSession"), 0);
    }
    cJSON *absent = routing_absent_providers(session, walk);
    if (absent != NULL && absent->child == NULL && routing_holds_own_login(walk->chain)) {
        cJSON_Delete(absent);
        return refuse_own(walk, wording);
    }
    cJSON *answer = NULL;
    if (absent != NULL && are_targets_gone(walk, session, absent)) {
        answer = refuse_choice(walk, session, wording);
    } else if (absent != NULL && (absent->child != NULL || session->is_unanswered ||
                           routing_plan_awaits(session->plan, routing_session_saw_any(session)) ||
                           cJSON_GetArraySize(session->providers) == 0)) {
        answer = refuse_unserved(walk, session, absent, wording);
    } else if (absent != NULL && raise_resolve_notices(walk, notices)) {
        answer = routing_answer_of(walk, no_model_step(walk, session), 0);
    }
    cJSON_Delete(absent);
    return answer;
}

/** Whether a model no slot holds was picked by its own id, which another provider may offer too. */
static int is_plain_pick(const step_walk *walk, const cJSON *resolution) {
    if (!is_offered(resolution)) {
        return 0;
    }
    const forebay_model_source first = {routing_walk_provider(walk, 0), routing_walk_model(walk, 0)};
    return !model_id_is_full(walk->requested, &first);
}

/** Whether the host is to read the record's file, which was never read, before the step goes by what the record knows. */
static int is_record_due(const step_walk *walk, const service_call *call) {
    return walk->is_record_unread && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "isRecordAwaited"));
}

/**
 * @implNote A refresh step and a refused model raise no resolve notice: the refresh may find the model offered, and the
 * ledger would hold back the true notice that follows; a refused model is served by nothing a notice could name.
 */
static cJSON *walk_over(step_walk *walk, const cJSON *resolution, const routing_session *session,
                        const service_call *call) {
    const cJSON *notices = cJSON_GetObjectItemCaseSensitive(resolution, "notices");
    walk->chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
    walk->own = cJSON_GetObjectItemCaseSensitive(call->argument, "own");
    walk->is_refreshed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "refreshed"));
    walk->interface_command =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(call->argument, "wording"), "interfaceCommand")->valuestring;
    walk->is_own_model = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isNative"));
    walk->is_picked = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isPicked"));
    walk->is_slot_name = walk->requested[0] != '\0' && !walk->is_picked && !walk->is_own_model;
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "needsPlan"))) {
        return routing_answer_of(walk, routing_kind_step("askSession"), 0);
    }
    const cJSON *either = cJSON_GetObjectItemCaseSensitive(resolution, "either");
    if (either != NULL && (walk->is_refreshed || !session->is_map_ahead)) {
        if (is_record_due(walk, call) && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isChosenTwice"))) {
            return routing_answer_of(walk, routing_kind_step("readServers"), 0);
        }
        return refuse_logged(walk, routing_either_step(walk, either, resolution, cJSON_GetObjectItemCaseSensitive(call->argument, "wording")));
    }
    walk->is_plain = is_plain_pick(walk, resolution);
    walk->is_server_kept = walk->is_plain || !(is_offered(resolution) || is_users_choice(walk, resolution));
    if (is_refresh_due(walk, session, is_users_choice(walk, resolution), walk->is_plain)) {
        return routing_answer_of(walk, routing_kind_step("refreshModels"), 0);
    }
    if (is_anybody_there(walk, session)) {
        walk->is_count = is_operation(call, "countTokens");
        if (walk->is_count) {
            return routing_holds_own_login(walk->chain) ? next_entry(walk, session->providers, 0) : estimated(walk);
        }
        if (walk->is_plain && is_record_due(walk, call)) {
            if (session->plan == NULL) {
                return routing_answer_of(walk, routing_kind_step("askSession"), 0);
            }
            if (routing_held_may_be_missing(session)) {
                return routing_answer_of(walk, routing_kind_step("readServers"), 0);
            }
        }
        if (walk->is_server_kept) {
            routing_held_recall(walk);
        }
        if (walk->is_plain && routing_held_is_missing(walk, session)) {
            if (session->plan == NULL) {
                return routing_answer_of(walk, routing_kind_step("askSession"), 0);
            }
            if (routing_held_is_planned(walk, session)) {
                return refuse_logged(walk, routing_held_step(walk, session));
            }
        }
        if (walk->is_plain && (session->is_asking || session->is_late) && !routing_held_is_first(walk)) {
            return refuse_logged(walk, routing_unsure_step(walk));
        }
        if (walk->is_plain && session->is_unanswered && !routing_raise_unsure(walk)) {
            return NULL;
        }
        return raise_resolve_notices(walk, notices) ? next_entry(walk, session->providers, 0) : NULL;
    }
    return unserved(walk, session, notices, cJSON_GetObjectItemCaseSensitive(call->argument, "wording"));
}

/**
 * Has a model several providers offer resolve to the running one that served it last, `*resolution` replaced, and leaves it at
 * nobody without such a one or when slots of the user's hold it at two.
 */
static spisor_status settle_by_server(step_walk *walk, const service_call *call, const routing_session *session, cJSON **resolution,
                                      service_reply *reply) {
    spisor_status status = SPISOR_OK;
    const cJSON *either = cJSON_GetObjectItemCaseSensitive(*resolution, "either");
    if (either == NULL || cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(*resolution, "isChosenTwice"))) {
        return SPISOR_OK;
    }
    routing_held_recall(walk);
    const char *full_id = routing_held_among(walk, either, session->providers);
    if (full_id == NULL) {
        return SPISOR_OK;
    }
    cJSON *settled = resolved(call, full_id, reply, &status);
    cJSON_Delete(*resolution);
    *resolution = settled;
    return status;
}

static spisor_status routed(const service_call *call, const routing_session *session, step_walk *walk,
                            service_reply *reply) {
    spisor_status status = SPISOR_OK;
    const cJSON *request = cJSON_GetObjectItemCaseSensitive(call->argument, "request");
    const cJSON *model = cJSON_GetObjectItemCaseSensitive(request, "model");
    const char *requested = model == NULL ? "" : model->valuestring;
    cJSON *resolution = resolved(call, requested, reply, &status);
    if (resolution == NULL) {
        return status;
    }
    walk->requested = requested;
    status = settle_by_server(walk, call, session, &resolution, reply);
    if (status == SPISOR_OK &&
        !take_outputs(cJSON_GetObjectItemCaseSensitive(resolution, "chain"), call, routing_session_maps_own_login(session))) {
        status = service_out_of_memory(reply);
    } else if (status == SPISOR_OK) {
        status = service_answer(walk_over(walk, resolution, session, call), reply);
    }
    cJSON_Delete(resolution);
    return status;
}

static int is_passed_through(const service_call *call) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(call->argument, "request"), "passThrough"));
}

/**
 * @implNote Only a bare session whose plan holds no provider sends a prompt upstream: in any other the upstream is a
 * vendor the user may not have chosen for it.
 */
static int is_sent_upstream(const service_call *call, const routing_session *session) {
    return is_passed_through(call) || (routing_session_is_bare(session) && routing_plan_is_empty(session->plan));
}

/** Whether the plan decides whether the request goes upstream, and the step was not handed it. */
static int is_plan_missing(const service_call *call, const routing_session *session) {
    return !is_passed_through(call) && session->plan == NULL && routing_session_is_bare(session);
}

static int is_routed(const service_call *call, const routing_session *session) {
    return !is_sent_upstream(call, session) && !is_plan_missing(call, session) && session->unreadable == NULL &&
           !is_operation(call, "otherPrompt") && !is_operation(call, "answeredHere");
}

/** Whether a request no provider takes may go to the application's own service on the login it was sent with. */
static int may_own_take(const service_call *call, const routing_session *session) {
    return session->unreadable == NULL && routing_session_maps_own_login(session) &&
           routing_own_has_login(cJSON_GetObjectItemCaseSensitive(call->argument, "own"));
}

static cJSON *foreign_model_step(const char *model, const char *fault) {
    char *message = routing_formatted("a batch, and any other request but /v1/messages, goes to your own login alone, and %s is "
                                      "%s: leave it out or send it to /v1/messages",
                                      model, fault);
    cJSON *step = message == NULL ? NULL : routing_reply_step("invalidRequest", BAD_REQUEST, message);
    spisor_memory_release(message);
    return step;
}

static cJSON *unnamed_model_step(void) {
    return routing_reply_step("invalidRequest", BAD_REQUEST,
                              "it cannot be told which models this request asks for, so it is not sent on: name a model in it, or in "
                              "each of its requests");
}

/**
 * Sends a prompt no provider takes to the own login when the user mapped every model in it there, or chose no model at all.
 *
 * @implNote The login's place in a chain does not count here, as nobody before it could answer such a request. One without
 * a body, such as the reading of a batch, holds no prompt.
 */
static spisor_status own_prompt(const service_call *call, const routing_session *session, step_walk *walk, service_reply *reply) {
    const cJSON *own = cJSON_GetObjectItemCaseSensitive(call->argument, "own");
    const cJSON *models = cJSON_GetObjectItemCaseSensitive(own, "models");
    int is_bodiless = !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(own, "hasBody"));
    const cJSON *model = NULL;
    if (models->child == NULL && !is_bodiless) {
        return service_answer(routing_answer_of(walk, session->is_unchosen ? unnamed_model_step() : routing_kept_prompt_step(), 0), reply);
    }
    cJSON_ArrayForEach(model, models) {
        spisor_status status = SPISOR_OK;
        cJSON *resolution = resolved(call, model->valuestring, reply, &status);
        if (resolution == NULL) {
            return status;
        }
        int is_mapped = session->is_unchosen || routing_holds_own_login(cJSON_GetObjectItemCaseSensitive(resolution, "chain"));
        int is_native = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isNative"));
        cJSON_Delete(resolution);
        if (!is_mapped || !is_native) {
            const char *fault = session->is_unchosen ? "none of its models" : "not mapped to it";
            return service_answer(routing_answer_of(walk, foreign_model_step(model->valuestring, fault), 0), reply);
        }
    }
    return service_answer(routing_answer_of(walk, routing_kind_step("passThrough"), 0), reply);
}

/** Sends a lookup of a model up when the own login is the first to answer it, else has the proxy answer it. */
static spisor_status looked_up(const service_call *call, const char *model, step_walk *walk, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    cJSON *resolution = resolved(call, model, reply, &status);
    if (resolution == NULL) {
        return status;
    }
    int is_owns = routing_is_own_login(cJSON_GetObjectItemCaseSensitive(resolution, "chain")->child) &&
                  cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isNative"));
    cJSON_Delete(resolution);
    return service_answer(routing_answer_of(walk, routing_kind_step(is_owns ? "passThrough" : "answerHere"), 0), reply);
}

/** The step of a request no model is resolved for. */
static cJSON *unrouted_step(const service_call *call, const routing_session *session) {
    if (is_sent_upstream(call, session)) {
        return routing_kind_step("passThrough");
    }
    if (is_plan_missing(call, session)) {
        return routing_kind_step("askSession");
    }
    if (is_operation(call, "answeredHere")) {
        return routing_kind_step("answerHere");
    }
    if (session->unreadable != NULL) {
        return routing_unreadable_step(session->unreadable, cJSON_GetObjectItemCaseSensitive(call->argument, "wording"));
    }
    return routing_kept_prompt_step();
}

/** @implNote A window that is opened anew asks for the picked model again, so only another pick helps. */
static char *pick_of_login(const step_walk *walk, const char *login) {
    return routing_formatted("no model is chosen, so your %s answers, and %s is none of its models: pick one of them %s%s, then "
                             ROUTING_SEND_AGAIN,
                             login, walk->requested, walk->pick_model == NULL ? "in the application's own list" : "with ",
                             walk->pick_model == NULL ? "" : walk->pick_model);
}

/** Refuses a prompt the own login cannot answer while no model is chosen. */
static cJSON *refuse_unchosen(step_walk *walk, const cJSON *wording) {
    char *place = routing_place_of_map(wording);
    const char *login = routing_own_login_name(walk->own);
    char *message = NULL;
    if (place != NULL && routing_own_has_login(walk->own) && walk->is_picked) {
        message = pick_of_login(walk, login);
    } else if (place != NULL && routing_own_has_login(walk->own)) {
        message = routing_formatted("no model is chosen, so your %s answers, and %s is none of its models: open a new window, or choose a "
                                    "model in %s, then " ROUTING_SEND_AGAIN,
                                    login, routing_walk_asked_for(walk), place);
    } else if (place != NULL) {
        message = routing_formatted("no model is chosen, and this window was opened without your %s: choose a model in %s, then "
                                    ROUTING_SEND_AGAIN ", or sign in and open a new window",
                                    login, place);
    }
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    int is_logged = step != NULL && routing_walk_log(walk, "warn", "refused: %s", message);
    spisor_memory_release(message);
    spisor_memory_release(place);
    if (!is_logged) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_answer_of(walk, step, 0);
}

/** Has the own login answer the message, or the count, as if the user had set the model to it. */
static spisor_status own_message(const service_call *call, const char *model, step_walk *walk, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    const cJSON *wording = cJSON_GetObjectItemCaseSensitive(call->argument, "wording");
    cJSON *resolution = resolved(call, model, reply, &status);
    cJSON *chain = cJSON_CreateArray();
    if (resolution != NULL && (chain == NULL || !service_push(chain, routing_own_login(0)))) {
        status = service_out_of_memory(reply);
    } else if (resolution != NULL) {
        walk->requested = model;
        walk->chain = chain;
        walk->is_count = is_operation(call, "countTokens");
        walk->is_own_model = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isNative"));
        walk->is_picked = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isPicked"));
        status = service_answer(does_own_serve(walk) ? next_entry(walk, NULL, 0) : refuse_unchosen(walk, wording), reply);
    }
    cJSON_Delete(chain);
    cJSON_Delete(resolution);
    return status;
}

/** Whether the request came with a body, which of what the proxy answers itself only a prompt it cannot read does. */
static int has_body(const service_call *call) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(call->argument, "own"), "hasBody"));
}

/**
 * Sends up what the proxy would answer itself, but for a model that is none of the login's, which a provider's window names,
 * and for a prompt that names none.
 */
static spisor_status own_answered_here(const service_call *call, const char *model, step_walk *walk, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    cJSON *resolution = model == NULL ? NULL : resolved(call, model, reply, &status);
    if (status != SPISOR_OK) {
        return status;
    }
    int is_foreign = resolution == NULL ? has_body(call) : !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isNative"));
    cJSON_Delete(resolution);
    return service_answer(routing_answer_of(walk, routing_kind_step(is_foreign ? "answerHere" : "passThrough"), 0), reply);
}

/** Answers a request while the user has chosen no model, or while that cannot be told. */
static spisor_status unchosen(const service_call *call, const routing_session *session, step_walk *walk, service_reply *reply) {
    const cJSON *request = cJSON_GetObjectItemCaseSensitive(call->argument, "request");
    const char *model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(request, "model"));
    const cJSON *wording = cJSON_GetObjectItemCaseSensitive(call->argument, "wording");
    const char *doubt = session->unreadable != NULL ? session->unreadable : session->doubt;
    int has_login;
    walk->own = cJSON_GetObjectItemCaseSensitive(call->argument, "own");
    walk->requested = model == NULL ? "" : model;
    walk->interface_command = cJSON_GetObjectItemCaseSensitive(wording, "interfaceCommand")->valuestring;
    has_login = routing_own_has_login(walk->own);
    if (is_operation(call, "answeredHere")) {
        return has_login && doubt == NULL ? own_answered_here(call, model, walk, reply)
                                          : service_answer(routing_answer_of(walk, routing_kind_step("answerHere"), 0), reply);
    }
    if (doubt != NULL) {
        cJSON *step = session->unreadable != NULL ? routing_unreadable_step(doubt, wording) : routing_doubtful_step(doubt, wording);
        return service_answer(routing_answer_of(walk, step, 0), reply);
    }
    if (!is_operation(call, "otherPrompt")) {
        return own_message(call, walk->requested, walk, reply);
    }
    return has_login ? own_prompt(call, session, walk, reply) : service_answer(refuse_unchosen(walk, wording), reply);
}

/**
 * The step of a request while nothing is chosen, or while that cannot be told, that no provider comes into; NULL for none.
 *
 * @implNote What is in doubt keeps every prompt but where no provider was ever there: it can then be meant for nobody else.
 */
static const char *step_beside_nobody(const service_call *call, const routing_session *session) {
    if (is_passed_through(call)) {
        return "passThrough";
    }
    if (routing_session_saw_any(session)) {
        return NULL;
    }
    if (session->plan == NULL) {
        return "askSession";
    }
    int is_sure = session->doubt == NULL && session->unreadable == NULL;
    int is_nobody_there = is_sure ? routing_plan_is_empty(session->plan) : routing_plan_names_nobody(session->plan);
    return is_nobody_there ? "passThrough" : NULL;
}

static spisor_status start_unchosen(const service_call *call, const routing_session *session, step_walk *walk, service_reply *reply) {
    const char *step = step_beside_nobody(call, session);
    return step != NULL ? service_answer(routing_answer_of(walk, routing_kind_step(step), 0), reply) : unchosen(call, session, walk, reply);
}

static spisor_status start_walk(const service_call *call, const cJSON *providers, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    routing_session session =
        routing_session_of(cJSON_GetObjectItemCaseSensitive(call->argument, "map"), providers,
                           cJSON_GetObjectItemCaseSensitive(call->argument, "session"));
    const cJSON *model =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(call->argument, "request"), "model");
    step_walk walk = {0};
    walk.models = cJSON_GetObjectItemCaseSensitive(call->argument, "models");
    walk.pick_model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(call->argument, "pickModel"));
    walk.takes_model_id = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "takesModelId"));
    walk.last_server = cJSON_GetObjectItemCaseSensitive(call->argument, "servedBefore");
    walk.is_record_unread = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "isRecordUnread"));
    if (!routing_walk_start(&walk)) {
        status = service_out_of_memory(reply);
    } else if (is_left_to_own(call, &session)) {
        status = start_unchosen(call, &session, &walk, reply);
    } else if (is_routed(call, &session)) {
        status = routed(call, &session, &walk, reply);
    } else if (may_own_take(call, &session) && is_operation(call, "otherPrompt")) {
        status = own_prompt(call, &session, &walk, reply);
    } else if (may_own_take(call, &session) && is_operation(call, "answeredHere") && model != NULL && !has_body(call)) {
        status = looked_up(call, model->valuestring, &walk, reply);
    } else {
        status = service_answer(routing_answer_of(&walk, unrouted_step(call, &session), 0), reply);
    }
    routing_walk_discard(&walk);
    return status;
}

spisor_status routing_step_call(const cJSON *argument, service_reply *reply) {
    service_call call = {argument};
    const cJSON *providers = cJSON_GetObjectItemCaseSensitive(argument, "providers");
    return cJSON_GetObjectItemCaseSensitive(argument, "walk") == NULL ? start_walk(&call, providers, reply)
                                                                       : continue_walk(&call, providers, reply);
}

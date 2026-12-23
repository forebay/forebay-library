#include "routing_step.h"

#include "spisor/allocation.h"

#include <stdlib.h>
#include <string.h>

#include "routing_outcome.h"
#include "routing_resolve.h"
#include "routing_plan.h"
#include "routing_session.h"
#include "routing_step_answer.h"
#include "routing_step_output.h"

#define BAD_GATEWAY 502
#define SERVICE_UNAVAILABLE 503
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

static int is_running(const cJSON *providers, const char *provider) {
    const cJSON *id = NULL;
    cJSON_ArrayForEach(id, providers) {
        if (strcmp(id->valuestring, provider) == 0) {
            return 1;
        }
    }
    return 0;
}

static cJSON *exhausted(step_walk *walk) {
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

static int skip_missing(step_walk *walk, int index) {
    char *message = routing_formatted("no running plugin provides %s, which routing chose to serve %s",
                                      routing_walk_entry_member(walk, index, "provider"),
                                      routing_walk_entry_member(walk, index, "model"));
    return routing_walk_remember_failure(walk, message) && routing_walk_log(walk, "warn", "%s", walk->failure);
}

/** Calls the first entry from `from` on whose provider runs; every entry before it is logged and skipped. */
static cJSON *next_entry(step_walk *walk, const cJSON *providers, int from) {
    int size = cJSON_GetArraySize(walk->chain);
    for (int index = from; index < size; index++) {
        if (is_running(providers, routing_walk_entry_member(walk, index, "provider"))) {
            walk->index = index;
            return routing_answer_of(walk, routing_call_provider_step(walk), 1);
        }
        if (!skip_missing(walk, index)) {
            return NULL;
        }
    }
    return exhausted(walk);
}

/** What a fallback notice says the first entry could not serve: `the request` when that names the entry's model. */
static const char *fallen_from(const step_walk *walk, const char *first) {
    return strcmp(walk->requested, first) == 0 ? "the request" : routing_walk_asked_for(walk);
}

/** @implNote Names each entry's provider too, since a chain may name one model at two providers. */
static int announce_fallback(step_walk *walk) {
    const char *serving = routing_walk_entry_member(walk, walk->index, "model");
    const char *first = routing_walk_entry_member(walk, 0, "model");
    return routing_walk_log(walk, "warn", "%s served %s in place of %s", serving, walk->requested, first) &&
           routing_walk_notice(walk, "fallback", "%s's %s could not serve %s, so %s's %s answered in its place.",
                               routing_walk_entry_member(walk, 0, "provider"), first, fallen_from(walk, first),
                               routing_walk_entry_member(walk, walk->index, "provider"), serving);
}

/**
 * Tells that the chain's first entry answered a model another provider served before.
 *
 * @implNote Of two that offer a model the first in order serves it, but until it has answered the other does, and one
 * conversation then goes on at another vendor. Told once it answered, since one that is asked may still fall through.
 */
static int announce_change(step_walk *walk) {
    const char *now = routing_walk_entry_member(walk, 0, "provider");
    if (walk->served_before == NULL || strcmp(walk->served_before, now) == 0) {
        return 1;
    }
    return routing_walk_log(walk, "info", "%s served %s, which %s served before", now, routing_walk_asked_for(walk),
                            walk->served_before) &&
           routing_walk_notice(walk, "provider_changed",
                               "%s served %s, which %s served before: map the model to one of them in "
                               "routing.modelMap to keep it there.",
                               now, routing_walk_asked_for(walk), walk->served_before);
}

/** @implNote A fallback serving is always logged: the user asked for one model and is answered by another. */
static cJSON *served(step_walk *walk, cJSON *step) {
    if (!(walk->index > 0 ? announce_fallback(walk) : announce_change(walk))) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_answer_of(walk, step, 0);
}

static spisor_status read_served(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    (void)providers;
    (void)report;
    return service_answer(served(walk, routing_kind_step("done")), reply);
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
                         routing_walk_entry_member(walk, walk->index, "provider"),
                         routing_walk_entry_member(walk, walk->index, "model"), what_follows(walk), walk->requested,
                         message)) {
        answer = next_entry(walk, providers, walk->index + 1);
    }
    return service_answer(answer, reply);
}

static cJSON *stream_failed_before_bytes(step_walk *walk, const cJSON *providers, const char *message) {
    if (!routing_walk_remember_failure(walk, routing_formatted("%s", message)) ||
        !routing_walk_log(walk, "warn", "the stream of %s failed on its first event, %s %s: %s",
                          routing_walk_entry_member(walk, walk->index, "model"), what_follows(walk), walk->requested,
                          message)) {
        return NULL;
    }
    return next_entry(walk, providers, walk->index + 1);
}

static cJSON *stream_failed_after_bytes(step_walk *walk, const char *message) {
    if (!routing_walk_log(walk, "warn", "a stream failed after its first event: %s", message)) {
        return NULL;
    }
    return served(walk, routing_end_stream_step(message));
}

static spisor_status read_stream_failed(step_walk *walk, const cJSON *providers, const cJSON *report,
                                        service_reply *reply) {
    const char *message = message_of(report);
    cJSON *answer = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(report, "afterBytes"))
                        ? stream_failed_after_bytes(walk, message)
                        : stream_failed_before_bytes(walk, providers, message);
    return service_answer(answer, reply);
}

static cJSON *rate_limited(step_walk *walk, const cJSON *providers, const cJSON *headers, const cJSON *outcome) {
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(outcome, "resetAt");
    routing_walk_remember_limit(walk, headers, reset_at == NULL ? 0 : reset_at->valuedouble);
    if (!routing_walk_log(walk, "warn", "%s is rate limited, %s %s",
                          routing_walk_entry_member(walk, walk->index, "model"), what_follows(walk), walk->requested)) {
        return NULL;
    }
    return next_entry(walk, providers, walk->index + 1);
}

/** @implNote A failure that is not rate limiting ends the request with the provider's own answer, no fallback tried. */
static spisor_status read_failure(step_walk *walk, const cJSON *providers, const cJSON *report, service_reply *reply) {
    cJSON *outcome = routing_outcome_of(report);
    if (outcome == NULL) {
        return service_out_of_memory(reply);
    }
    const cJSON *headers = cJSON_GetObjectItemCaseSensitive(report, "headers");
    cJSON *answer = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(outcome, "rateLimited"))
                        ? rate_limited(walk, providers, headers, outcome)
                        : routing_answer_of(walk, routing_provider_failure_step(report), 0);
    cJSON_Delete(outcome);
    return service_answer(answer, reply);
}

static const report_reading report_readings[] = {
    {"response", read_served},
    {"streamed", read_served},
    {"streamFailed", read_stream_failed},
    {"thrown", read_thrown},
    {"failure", read_failure},
};

static report_reader reader_for(const char *kind) {
    for (size_t index = 0; index < sizeof(report_readings) / sizeof(report_readings[0]); index++) {
        if (strcmp(report_readings[index].kind, kind) == 0) {
            return report_readings[index].read;
        }
    }
    return NULL;
}

static spisor_status continue_walk(const service_call *call, const cJSON *providers, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    const cJSON *report = cJSON_GetObjectItemCaseSensitive(call->argument, "report");
    report_reader read = reader_for(cJSON_GetObjectItemCaseSensitive(report, "kind")->valuestring);
    step_walk walk = {0};
    const cJSON *handed_back = cJSON_GetObjectItemCaseSensitive(call->argument, "walk");
    if (!routing_walk_start(&walk) || !routing_walk_read(handed_back, &walk)) {
        status = service_out_of_memory(reply);
    } else {
        status = read(&walk, providers, report, reply);
    }
    routing_walk_discard(&walk);
    return status;
}

static char *login_hints(const cJSON *providers, const char *command) {
    char *hints = NULL;
    const cJSON *id = NULL;
    cJSON_ArrayForEach(id, providers) {
        char *longer = hints == NULL ? routing_formatted("%s %s login", command, id->valuestring)
                                     : routing_formatted("%s or %s %s login", hints, command, id->valuestring);
        spisor_memory_release(hints);
        if (longer == NULL) {
            return NULL;
        }
        hints = longer;
    }
    return hints == NULL ? routing_formatted("%s", "") : hints;
}

static cJSON *no_model_step(const step_walk *walk, const routing_session *session, const cJSON *wording) {
    const char *command = cJSON_GetObjectItemCaseSensitive(wording, "loginCommand")->valuestring;
    const char *settings = cJSON_GetObjectItemCaseSensitive(wording, "settingsFile")->valuestring;
    char *hints = login_hints(session->providers, command);
    char *next = routing_plan_of_next(session->plan);
    char *message = hints == NULL || next == NULL
                        ? NULL
                        : routing_formatted("no running provider offers a model for %s; log a provider in with %s, or set "
                                            "routing.modelMap in %s%s",
                                            walk->requested, hints, settings, next);
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(hints);
    spisor_memory_release(next);
    spisor_memory_release(message);
    return step;
}

static int is_serving_what_was_asked(const step_walk *walk) {
    return strcmp(routing_walk_entry_member(walk, 0, "model"), walk->requested) == 0;
}

/** The resolution's notice `kind` as a sentence, worded over the chain it resolved. */
static int raise_resolve_notice(step_walk *walk, const char *kind) {
    if (strcmp(kind, "healed") == 0 && is_serving_what_was_asked(walk)) {
        return 1;
    }
    if (strcmp(kind, "healed") == 0) {
        return routing_walk_notice(walk, kind,
                                   "Routing picked %s to serve %s, since the model map holds no choice for it that "
                                   "is still offered.",
                                   routing_walk_entry_member(walk, 0, "model"), routing_walk_asked_for(walk));
    }
    if (cJSON_GetArraySize(walk->chain) == 0) {
        return routing_walk_notice(walk, kind, "No provider offers %s, and no default model is set to serve it.",
                                   walk->requested);
    }
    return routing_walk_notice(walk, kind, "No provider offers %s, so the default model %s serves it in its place.",
                               walk->requested, routing_walk_entry_member(walk, 0, "model"));
}

static int log_resolve_notices(step_walk *walk, const cJSON *notices) {
    const cJSON *notice = NULL;
    cJSON_ArrayForEach(notice, notices) {
        if (!routing_walk_log(walk, "info", "routing %s: %s", walk->requested, notice->valuestring)) {
            return 0;
        }
    }
    return 1;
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

/**
 * @implNote A model nothing serves is asked for again once: a login after the last refresh offers models the snapshot
 * lacks, and a provider that has not answered may have by then. One that is served waits only for a provider an open
 * round still asks, and only when its answer may change by whom.
 */
static int is_refresh_due(const step_walk *walk, const routing_session *session, const service_call *call) {
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "refreshed"))) {
        return 0;
    }
    if (routing_session_runs_any(session, walk->chain)) {
        return session->is_asking && !routing_session_is_settled(session, walk);
    }
    return session->is_unanswered ||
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
    cJSON *step = routing_unserved_step(session, walk, absent, wording);
    const cJSON *reply = cJSON_GetObjectItemCaseSensitive(step, "reply");
    if (step == NULL || !routing_walk_log(walk, "warn", "refused: %s",
                                          cJSON_GetObjectItemCaseSensitive(reply, "message")->valuestring)) {
        cJSON_Delete(step);
        return NULL;
    }
    return routing_answer_of(walk, step, 0);
}

/** Answers a model no running provider serves, once a refresh is not due or was no help. */
static cJSON *unserved(step_walk *walk, const routing_session *session, const cJSON *notices, const cJSON *wording) {
    if (session->plan == NULL) {
        return routing_answer_of(walk, routing_kind_step("askSession"), 0);
    }
    cJSON *absent = routing_absent_providers(session, walk);
    cJSON *answer = NULL;
    if (absent != NULL && (absent->child != NULL || session->is_unanswered ||
                           routing_plan_awaits(session->plan, routing_session_saw_any(session)) ||
                           cJSON_GetArraySize(session->providers) == 0)) {
        answer = refuse_unserved(walk, session, absent, wording);
    } else if (absent != NULL && raise_resolve_notices(walk, notices)) {
        answer = routing_answer_of(walk, no_model_step(walk, session, wording), 0);
    }
    cJSON_Delete(absent);
    return answer;
}

/** @implNote No provider's contract counts tokens, so the caller estimates them and no prompt leaves for a count. */
static cJSON *estimated(step_walk *walk) {
    if (!routing_walk_log(walk, "info", "the tokens of a request for %s are estimated here, since no provider counts them",
                          routing_walk_asked_for(walk))) {
        return NULL;
    }
    return routing_answer_of(walk, routing_kind_step("estimateTokens"), 0);
}

/** Has the walk remember who served the model before, unless the user mapped it. */
static void remember_served_before(step_walk *walk, const cJSON *resolution, const service_call *call) {
    const cJSON *request = cJSON_GetObjectItemCaseSensitive(call->argument, "request");
    int is_users_choice =
        routing_is_mapped(walk->chain) && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isOffered"));
    walk->served_before =
        is_users_choice ? NULL : cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(request, "servedBy"));
}

/**
 * @implNote A refresh step and a refused model raise no resolve notice: the refresh may find the model offered, and the
 * ledger would hold back the true notice that follows; a refused model is served by nothing a notice could name.
 */
static cJSON *walk_over(step_walk *walk, const cJSON *resolution, const routing_session *session,
                        const service_call *call) {
    const cJSON *notices = cJSON_GetObjectItemCaseSensitive(resolution, "notices");
    walk->chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
    if (!log_resolve_notices(walk, notices)) {
        return NULL;
    }
    if (is_refresh_due(walk, session, call)) {
        return routing_answer_of(walk, routing_kind_step("refreshModels"), 0);
    }
    if (routing_session_runs_any(session, walk->chain)) {
        if (is_operation(call, "countTokens")) {
            return estimated(walk);
        }
        remember_served_before(walk, resolution, call);
        return raise_resolve_notices(walk, notices) ? next_entry(walk, session->providers, 0) : NULL;
    }
    return unserved(walk, session, notices, cJSON_GetObjectItemCaseSensitive(call->argument, "wording"));
}

static spisor_status routed(const service_call *call, const routing_session *session, step_walk *walk,
                            service_reply *reply) {
    spisor_status status = SPISOR_OK;
    const cJSON *request = cJSON_GetObjectItemCaseSensitive(call->argument, "request");
    const cJSON *model = cJSON_GetObjectItemCaseSensitive(request, "model");
    const char *requested = model == NULL ? "" : model->valuestring;
    routing_profile profile;
    if (!routing_read_profile(cJSON_GetObjectItemCaseSensitive(call->argument, "profile"), ROUTING_RESOLUTION_NEEDS,
                              &profile, reply, &status)) {
        return status;
    }
    routing_refusal refusal = {0, "", NULL};
    const cJSON *models = cJSON_GetObjectItemCaseSensitive(call->argument, "models");
    cJSON *resolution = routing_resolution(&profile, cJSON_GetObjectItemCaseSensitive(call->argument, "map"), models,
                                           requested, &refusal);
    if (resolution == NULL) {
        return routing_answer_refusal(&refusal, reply);
    }
    walk->requested = requested;
    if (!routing_chain_take_outputs(cJSON_GetObjectItemCaseSensitive(resolution, "chain"), models,
                                    cJSON_GetObjectItemCaseSensitive(call->argument, "profile"))) {
        status = service_out_of_memory(reply);
    } else {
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
        return routing_unreadable_step(session, cJSON_GetObjectItemCaseSensitive(call->argument, "wording"));
    }
    return routing_kept_prompt_step();
}

static spisor_status start_walk(const service_call *call, const cJSON *providers, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    routing_session session =
        routing_session_of(cJSON_GetObjectItemCaseSensitive(call->argument, "map"), providers,
                           cJSON_GetObjectItemCaseSensitive(call->argument, "session"));
    step_walk walk = {0};
    if (!routing_walk_start(&walk)) {
        status = service_out_of_memory(reply);
    } else if (is_routed(call, &session)) {
        status = routed(call, &session, &walk, reply);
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

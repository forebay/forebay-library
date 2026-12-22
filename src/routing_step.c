#include "routing_step.h"

#include "spisor/allocation.h"

#include <stdlib.h>
#include <string.h>

#include "routing_outcome.h"
#include "routing_resolve.h"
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

/** The model the request asked for, or `the request` for one naming none, as a notice's sentence names it. */
static const char *asked_for(const step_walk *walk) {
    return walk->requested[0] == '\0' ? "the request" : walk->requested;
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
                                 asked_for(walk))) {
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

static int is_any_running(const step_walk *walk, const cJSON *providers) {
    int size = cJSON_GetArraySize(walk->chain);
    for (int index = 0; index < size; index++) {
        if (is_running(providers, routing_walk_entry_member(walk, index, "provider"))) {
            return 1;
        }
    }
    return 0;
}

static int is_named_before(const step_walk *walk, int index) {
    for (int before = 0; before < index; before++) {
        if (strcmp(routing_walk_entry_member(walk, before, "provider"),
                   routing_walk_entry_member(walk, index, "provider")) == 0) {
            return 1;
        }
    }
    return 0;
}

/** The chain's providers, each once, as `alpha, beta`, and how many into `*count`; NULL when memory runs out. */
static char *chain_providers(const step_walk *walk, int *count) {
    char *names = NULL;
    int size = cJSON_GetArraySize(walk->chain);
    *count = 0;
    for (int index = 0; index < size; index++) {
        if (is_named_before(walk, index)) {
            continue;
        }
        const char *provider = routing_walk_entry_member(walk, index, "provider");
        char *longer = routing_formatted("%s%s%s", names == NULL ? "" : names, names == NULL ? "" : ", ", provider);
        spisor_memory_release(names);
        if (longer == NULL) {
            return NULL;
        }
        names = longer;
        ++*count;
    }
    return names;
}

/** The refusal of a model whose every provider is gone, naming them. */
static cJSON *not_running_step(const step_walk *walk, const cJSON *providers, const cJSON *wording) {
    int count = 0;
    char *names = chain_providers(walk, &count);
    char *message =
        names == NULL ? NULL
                      : routing_formatted("the provider%s %s %s not running%s, so nothing serves %s: start %s, or set "
                                          "routing.modelMap in %s",
                                          count == 1 ? "" : "s", names, count == 1 ? "is" : "are",
                                          cJSON_GetArraySize(providers) == 0 ? ", and no other is" : "",
                                          asked_for(walk), count == 1 ? "it" : "one of them",
                                          cJSON_GetObjectItemCaseSensitive(wording, "settingsFile")->valuestring);
    cJSON *step = message == NULL ? NULL : routing_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(names);
    spisor_memory_release(message);
    return step;
}

/** Refuses a chain none of whose providers runs, each logged as skipped. */
static cJSON *refuse_not_running(step_walk *walk, const cJSON *providers, const cJSON *wording) {
    int size = cJSON_GetArraySize(walk->chain);
    for (int index = 0; index < size; index++) {
        if (!skip_missing(walk, index)) {
            return NULL;
        }
    }
    return routing_answer_of(walk, not_running_step(walk, providers, wording), 0);
}

/** What a fallback notice says the first entry could not serve: `the request` when that names the entry's model. */
static const char *fallen_from(const step_walk *walk, const char *first) {
    return strcmp(walk->requested, first) == 0 ? "the request" : asked_for(walk);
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

/** @implNote A fallback serving is always logged: the user asked for one model and is answered by another. */
static cJSON *served(step_walk *walk, cJSON *step) {
    if (walk->index > 0 && !announce_fallback(walk)) {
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

static cJSON *no_model_step(const step_walk *walk, const cJSON *providers, const cJSON *wording) {
    const char *command = cJSON_GetObjectItemCaseSensitive(wording, "loginCommand")->valuestring;
    const char *settings = cJSON_GetObjectItemCaseSensitive(wording, "settingsFile")->valuestring;
    char *hints = login_hints(providers, command);
    char *message = hints == NULL ? NULL
                                  : routing_formatted("no running provider offers a model for %s; log a provider in "
                                                      "with %s, or set routing.modelMap in %s",
                                                      walk->requested, hints, settings);
    cJSON *step = message == NULL ? NULL : routing_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(hints);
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
                                   routing_walk_entry_member(walk, 0, "model"), asked_for(walk));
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

static int is_refresh_due(const step_walk *walk, const service_call *call) {
    return cJSON_GetArraySize(walk->chain) == 0 &&
           !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "refreshed"));
}

/**
 * @implNote An empty chain is answered with a refresh first, since a login after the last refresh offers
 * models the snapshot lacks; only an empty chain after that refresh is refused. A refresh step raises no resolve
 * notice: the refresh may find the model offered, and the ledger would hold back the true notice that follows. A chain
 * none of whose providers runs raises none either, since it serves nothing.
 */
static cJSON *walk_over(step_walk *walk, const cJSON *resolution, const cJSON *providers, const service_call *call) {
    const cJSON *notices = cJSON_GetObjectItemCaseSensitive(resolution, "notices");
    const cJSON *wording = cJSON_GetObjectItemCaseSensitive(call->argument, "wording");
    walk->chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
    if (!log_resolve_notices(walk, notices)) {
        return NULL;
    }
    if (is_refresh_due(walk, call)) {
        return routing_answer_of(walk, routing_kind_step("refreshModels"), 0);
    }
    if (cJSON_GetArraySize(walk->chain) > 0 && !is_any_running(walk, providers)) {
        return refuse_not_running(walk, providers, wording);
    }
    if (!raise_resolve_notices(walk, notices)) {
        return NULL;
    }
    if (cJSON_GetArraySize(walk->chain) > 0) {
        return next_entry(walk, providers, 0);
    }
    return routing_answer_of(walk, no_model_step(walk, providers, wording), 0);
}

/**
 * Whether nothing that runs serves the model: no provider does and nobody mapped the model, so routing chose at most a
 * default of its own, or the chain is still empty after the refresh.
 */
static int is_left_to_the_gone(const cJSON *chain, const cJSON *providers, const service_call *call) {
    if (cJSON_GetArraySize(providers) == 0) {
        return !routing_is_mapped(chain);
    }
    return cJSON_GetArraySize(chain) == 0 &&
           cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(call->argument, "refreshed"));
}

/** Replaces a member the resolution has, taking `item`; 0 when memory runs out or `item` is NULL for it. */
static int replace_member(cJSON *resolution, const char *name, cJSON *item) {
    if (item == NULL || !cJSON_ReplaceItemInObjectCaseSensitive(resolution, name, item)) {
        cJSON_Delete(item);
        return 0;
    }
    return 1;
}

/** Puts the gone provider that listed the model in the resolution's place, when one did; 0 when memory runs out. */
static int name_the_gone(cJSON *resolution, const cJSON *map, const char *requested) {
    cJSON *gone = routing_gone_chain(map, requested);
    if (gone != NULL && cJSON_GetArraySize(gone) == 0) {
        cJSON_Delete(gone);
        return 1;
    }
    return replace_member(resolution, "chain", gone) &&
           replace_member(resolution, "notices", cJSON_CreateArray());
}

/**
 * @implNote With no provider running a model goes upstream only when no user mapped it and no provider listed it: any
 * other would reach a vendor its user did not choose for it, prompt and all.
 */
static cJSON *walk_or_pass_through(step_walk *walk, cJSON *resolution, const cJSON *providers,
                                   const service_call *call) {
    const cJSON *map = cJSON_GetObjectItemCaseSensitive(call->argument, "map");
    const cJSON *chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
    if (is_left_to_the_gone(chain, providers, call)) {
        if (!name_the_gone(resolution, map, walk->requested)) {
            return NULL;
        }
        chain = cJSON_GetObjectItemCaseSensitive(resolution, "chain");
        if (cJSON_GetArraySize(providers) == 0 && !routing_is_mapped(chain)) {
            return routing_answer_of(walk, routing_kind_step("passThrough"), 0);
        }
    }
    return walk_over(walk, resolution, providers, call);
}

static spisor_status routed(const service_call *call, const cJSON *providers, step_walk *walk, service_reply *reply) {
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
        status = service_answer(walk_or_pass_through(walk, resolution, providers, call), reply);
    }
    cJSON_Delete(resolution);
    return status;
}

static int is_passed_through(const service_call *call) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(call->argument, "request"), "passThrough"));
}

static spisor_status start_walk(const service_call *call, const cJSON *providers, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    step_walk walk = {0};
    if (!routing_walk_start(&walk)) {
        status = service_out_of_memory(reply);
    } else if (is_passed_through(call)) {
        status = service_answer(routing_answer_of(&walk, routing_kind_step("passThrough"), 0), reply);
    } else {
        status = routed(call, providers, &walk, reply);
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

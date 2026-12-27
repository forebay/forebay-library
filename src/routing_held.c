#include "routing_held.h"

#include <string.h>

#include "model_id.h"
#include "routing_plan.h"
#include "routing_server_record.h"
#include "routing_step_answer.h"
#include "routing_unsure.h"
#include "service_support.h"
#include "spisor/allocation.h"

#define SERVICE_UNAVAILABLE 503
#define TRY_AGAIN "try again shortly"

/** How the provider stands as the beginning of a sentence, freed, and what the user does about it. */
typedef struct standing {
    char *wrong;
    const char *way_out;
    int may_end_itself;
} standing;

static const char *text_of(const cJSON *object, const char *name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
}

void routing_held_recall(step_walk *walk) {
    walk->served_before = walk->last_server;
}

static cJSON *learned_json(const step_walk *walk, const cJSON *report) {
    const forebay_server server = {walk->requested, routing_walk_provider(walk, walk->index), text_of(report, "plugin"),
                                   cJSON_GetObjectItemCaseSensitive(report, "now")->valuedouble, walk->is_record_unread ? 1u : 0u};
    cJSON *learned = routing_server_json(&server);
    if (learned != NULL && cJSON_AddStringToObject(learned, "model", walk->requested) == NULL) {
        cJSON_Delete(learned);
        return NULL;
    }
    return learned;
}

cJSON *routing_held_learned(const step_walk *walk, const cJSON *report, cJSON *answer) {
    if (answer == NULL || !walk->is_server_kept || routing_walk_is_own(walk, walk->index) ||
        service_add(answer, "learned", learned_json(walk, report))) {
        return answer;
    }
    cJSON_Delete(answer);
    return NULL;
}

const char *routing_held_before(const step_walk *walk) {
    const char *before = text_of(walk->served_before, "provider");
    int is_moved = before != NULL && !routing_walk_is_own(walk, 0) && strcmp(before, routing_walk_provider(walk, 0)) != 0;
    return is_moved ? before : NULL;
}

int routing_held_is_first(const step_walk *walk) {
    const char *before = text_of(walk->served_before, "provider");
    return before != NULL && strcmp(before, routing_walk_provider(walk, 0)) == 0;
}

const char *routing_held_among(const step_walk *walk, const cJSON *ids, const cJSON *providers) {
    const char *before = text_of(walk->served_before, "provider");
    const cJSON *id = NULL;
    if (before == NULL || !routing_is_listed(providers, before)) {
        return NULL;
    }
    const forebay_model_source server = {before, walk->requested};
    cJSON_ArrayForEach(id, ids) {
        if (model_id_is_full(id->valuestring, &server)) {
            return id->valuestring;
        }
    }
    return NULL;
}

int routing_held_is_missing(const step_walk *walk, const routing_session *session) {
    const char *before = routing_held_before(walk);
    return before != NULL && !routing_is_listed(session->providers, before);
}

static int is_true(const cJSON *planned, const char *name) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(planned, name));
}

/** The planned provider that served the model, by its name or as its plugin; NULL for none and for one the user took away. */
static const cJSON *planned_one(const step_walk *walk, const cJSON *plan) {
    const cJSON *planned = NULL;
    const char *plugin = text_of(walk->served_before, "plugin");
    cJSON_ArrayForEach(planned, cJSON_GetObjectItemCaseSensitive(plan, "planned")) {
        const char *id = text_of(planned, "id");
        int is_it = strcmp(id, text_of(walk->served_before, "provider")) == 0 || (plugin != NULL && strcmp(id, plugin) == 0);
        if (is_it && !is_true(planned, "off") && !is_true(planned, "unwanted")) {
            return planned;
        }
    }
    return NULL;
}

/** @implNote A plan names a provider by its plugin while it has not told its name, so those that serve are counted, not compared. */
int routing_held_may_be_missing(const routing_session *session) {
    const cJSON *planned = NULL;
    int wanted = 0;
    int is_any_down = 0;
    cJSON_ArrayForEach(planned, cJSON_GetObjectItemCaseSensitive(session->plan, "planned")) {
        int is_wanted = !is_true(planned, "off") && !is_true(planned, "unwanted");
        wanted += is_wanted;
        is_any_down |= is_wanted && !is_true(planned, "serving");
    }
    return is_any_down || wanted > cJSON_GetArraySize(session->providers) || text_of(session->plan, "unknown") != NULL ||
           session->is_asking || session->is_late;
}

int routing_held_is_planned(const step_walk *walk, const routing_session *session) {
    return text_of(session->plan, "unknown") != NULL || planned_one(walk, session->plan) != NULL;
}

static standing unknown_standing(const char *provider, const cJSON *plan) {
    const char *fix = text_of(plan, "unknownFix");
    return (standing){routing_formatted("it cannot be told whether the provider %s runs, as %s", provider, text_of(plan, "unknown")),
                      fix == NULL ? ROUTING_START_AGAIN : fix, 0};
}

/** @implNote A layer can serve a moment before its provider is offered, so one nobody asks and that did not fail is on its way. */
static standing serving_standing(const char *provider, const routing_session *session) {
    if (session->is_asking || session->is_late) {
        return (standing){routing_formatted("the provider %s has not answered yet which models it serves", provider), TRY_AGAIN, 1};
    }
    return session->is_unanswered
               ? (standing){routing_formatted("the provider %s has not answered which models it serves", provider), ROUTING_START_AGAIN, 0}
               : (standing){routing_formatted("the provider %s is not there yet", provider), TRY_AGAIN, 1};
}

static standing standing_of(const step_walk *walk, const routing_session *session) {
    const char *provider = text_of(walk->served_before, "provider");
    const cJSON *planned = planned_one(walk, session->plan);
    if (planned == NULL) {
        return unknown_standing(provider, session->plan);
    }
    if (is_true(planned, "serving")) {
        return serving_standing(provider, session);
    }
    int is_awaited = is_true(planned, "awaited");
    return (standing){routing_formatted("the provider %s is not %s, as %s", provider, is_awaited ? "there yet" : "running",
                                        text_of(planned, "reason")),
                      is_awaited ? TRY_AGAIN : ROUTING_START_AGAIN, is_awaited};
}

cJSON *routing_held_step(const step_walk *walk, const routing_session *session) {
    const char *before = text_of(walk->served_before, "provider");
    standing stands = standing_of(walk, session);
    char *other = routing_way_by_full_id(walk);
    char *message = stands.wrong == NULL || other == NULL
                        ? NULL
                        : routing_formatted("%s, and it served %s last, so nothing was sent to %s, which offers it too: %s%s, or switch "
                                            "%s off in the interface, which %s opens",
                                            stands.wrong, walk->requested, routing_walk_provider(walk, 0), other, stands.way_out, before,
                                            walk->interface_command);
    cJSON *step = message == NULL          ? NULL
                  : stands.may_end_itself ? routing_reply_step("apiError", SERVICE_UNAVAILABLE, message)
                                          : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    spisor_memory_release(other);
    spisor_memory_release(stands.wrong);
    return step;
}

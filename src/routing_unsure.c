#include "routing_unsure.h"

#include "routing_plan.h"
#include "routing_session.h"
#include "routing_step_answer.h"
#include "spisor/allocation.h"

#define SERVICE_UNAVAILABLE 503

/** The full id of the first entry as a way out that another one follows, empty where the application takes none; to free. */
static char *way_by_full_id(const step_walk *walk) {
    if (!walk->takes_model_id) {
        return routing_formatted("%s", "");
    }
    const char *provider = routing_walk_provider(walk, 0);
    const char *model = routing_walk_model(walk, 0);
    return walk->pick_model == NULL ? routing_formatted("ask for %s:%s, or ", provider, model)
                                    : routing_formatted("pick %s:%s with %s, or ", provider, model, walk->pick_model);
}

cJSON *routing_unsure_step(const step_walk *walk) {
    char *way_out = way_by_full_id(walk);
    char *message = way_out == NULL ? NULL
                                    : routing_formatted("%s may be another provider's model too, as one has not answered yet which "
                                                        "models it serves: %stry again shortly",
                                                        walk->requested, way_out);
    cJSON *step = message == NULL ? NULL : routing_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    spisor_memory_release(way_out);
    return step;
}

int routing_raise_unsure(step_walk *walk) {
    const char *provider = routing_walk_provider(walk, 0);
    char *way_out = walk->takes_model_id ? routing_formatted(": ask for %s:%s to keep it at %s", provider, routing_walk_model(walk, 0), provider)
                                         : routing_formatted("%s", "");
    int is_raised = way_out != NULL &&
                    routing_walk_log(walk, "info", "%s serves %s, though a provider has not said which models it serves", provider,
                                     walk->requested) &&
                    routing_walk_notice(walk, "provider_unsure",
                                        "%s answers %s, though a provider has not said which models it serves%s.", provider,
                                        walk->requested, way_out);
    spisor_memory_release(way_out);
    return is_raised;
}

/** Whether each provider an id of `ids` names offers the model, so the application's list holds every one of them. */
static int are_listed(const step_walk *walk, const cJSON *ids) {
    int offering = 0;
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, walk->models) {
        offering += cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(provider, "models"), walk->requested) != NULL;
    }
    return offering >= cJSON_GetArraySize(ids);
}

/** What the user does to say which of the providers they mean, to free; NULL when memory runs out. */
static char *way_to_one(const step_walk *walk, const cJSON *ids, const cJSON *wording) {
    if (!walk->takes_model_id && !are_listed(walk, ids)) {
        char *place = routing_place_of_map(wording);
        char *way_out = place == NULL ? NULL : routing_formatted("leave it at one of them in %s", place);
        spisor_memory_release(place);
        return way_out;
    }
    char *others = routing_joined(ids, " or ");
    char *way_out = others == NULL             ? NULL
                    : walk->pick_model == NULL ? routing_formatted("pick %s in the application's own list", others)
                                               : routing_formatted("pick %s with %s", others, walk->pick_model);
    spisor_memory_release(others);
    return way_out;
}

cJSON *routing_either_step(const step_walk *walk, const cJSON *ids, const cJSON *resolution, const cJSON *wording) {
    int is_chosen_twice = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resolution, "isChosenTwice"));
    char *way_out = way_to_one(walk, ids, wording);
    char *message = way_out == NULL ? NULL
                                    : routing_formatted("%s is %s more than one provider: %s, then " ROUTING_SEND_AGAIN, walk->requested,
                                                        is_chosen_twice ? "in your slots at" : "offered by", way_out);
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    spisor_memory_release(way_out);
    return step;
}

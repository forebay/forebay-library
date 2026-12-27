#include "routing_session.h"

#include "spisor/allocation.h"

#include <string.h>

#include "model_id.h"
#include "routing_plan.h"
#include "routing_resolve.h"
#include "routing_step_answer.h"

#define BAD_REQUEST 400
#define SERVICE_UNAVAILABLE 503

static const char *text_of(const cJSON *object, const char *name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
}

/** Whether the unanswered slot's one assignment says `state`. */
static int is_in_state(const cJSON *unanswered, const char *state) {
    return unanswered != NULL && unanswered->child != NULL && strcmp(text_of(unanswered->child, "model"), state) == 0;
}

routing_session routing_session_of(const cJSON *map, const cJSON *providers, const cJSON *plan) {
    const cJSON *unreadable = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNREADABLE_SLOT);
    const cJSON *unanswered = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNANSWERED_SLOT);
    const cJSON *unchosen = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNCHOSEN_SLOT);
    routing_session session = {map, providers, cJSON_GetObjectItemCaseSensitive(map, ROUTING_GONE_SLOT), NULL,
                               unanswered != NULL, is_in_state(unanswered, ROUTING_ASKING),
                               is_in_state(unanswered, ROUTING_LATE), is_in_state(unanswered, ROUTING_SILENT),
                               cJSON_GetObjectItemCaseSensitive(map, ROUTING_AHEAD_SLOT) != NULL, plan, 0, NULL};
    if (unreadable != NULL) {
        session.unreadable = unreadable->child == NULL ? "" : text_of(unreadable->child, "model");
    }
    session.is_unchosen = unchosen != NULL && unchosen->child == NULL;
    session.doubt = unchosen == NULL || unchosen->child == NULL ? NULL : text_of(unchosen->child, "model");
    return session;
}

static int is_anything_mapped(const cJSON *map) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        if (!routing_is_reserved_slot(chain->string) && cJSON_GetArraySize(chain) > 0) {
            return 1;
        }
    }
    return 0;
}

int routing_session_saw_any(const routing_session *session) {
    return cJSON_GetArraySize(session->providers) > 0 || session->gone != NULL || session->is_unanswered;
}

int routing_session_is_bare(const routing_session *session) {
    return !routing_session_saw_any(session) && session->unreadable == NULL && !is_anything_mapped(session->map);
}

int routing_session_maps_own_login(const routing_session *session) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, session->map) {
        if (routing_holds_own_login(chain)) {
            return 1;
        }
    }
    return 0;
}

int routing_session_is_settled(const routing_session *session, const step_walk *walk, int is_users_choice) {
    for (int index = 0; index < cJSON_GetArraySize(walk->chain); index++) {
        if (!routing_walk_is_own(walk, index) && !routing_walk_is_offered(walk, session->providers, index)) {
            return 0;
        }
    }
    const forebay_model_source first = {routing_walk_provider(walk, 0), routing_walk_model(walk, 0)};
    return is_users_choice || model_id_is_full(walk->requested, &first);
}

char *routing_place_of_map(const cJSON *wording) {
    const char *file = text_of(wording, "settingsFile");
    return file != NULL ? routing_formatted("routing.modelMap of %s", file)
                        : routing_formatted("the interface, which %s opens", text_of(wording, "interfaceCommand"));
}

cJSON *routing_unreadable_step(const char *why, const cJSON *wording) {
    const char *file = text_of(wording, "settingsFile");
    char *message = file != NULL ? routing_formatted("no request is routed, since %s: repair it in %s, then " ROUTING_SEND_AGAIN,
                                                     why, file)
                                 : routing_formatted("no request is routed, since %s: choose the models again in the interface, "
                                                     "which %s opens, then " ROUTING_SEND_AGAIN,
                                                     why, text_of(wording, "interfaceCommand"));
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    return step;
}

cJSON *routing_doubtful_step(const char *why, const cJSON *wording) {
    char *message = routing_formatted("nothing was sent: %s. The interface, which %s opens, shows it too; then " ROUTING_SEND_AGAIN, why,
                                      text_of(wording, "interfaceCommand"));
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    return step;
}

cJSON *routing_kept_prompt_step(void) {
    return routing_reply_step("invalidRequest", BAD_REQUEST,
                              "this session's models are served by its providers, which take no batch and no other "
                              "request of this kind, and its prompt is not sent to the upstream: send it to "
                              "/v1/messages");
}

/** Adds each provider of the chain to `names` once, but those running and one with no name; 0 when memory runs out. */
static int name_absent(cJSON *names, const routing_session *session, const cJSON *chain) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        const char *provider = routing_is_own_login(entry) ? "" : text_of(entry, "provider");
        if (provider[0] != '\0' && !routing_is_listed(session->providers, provider) && !routing_is_listed(names, provider) &&
            !service_push(names, cJSON_CreateString(provider))) {
            return 0;
        }
    }
    return 1;
}

/** Names the planned provider whose full id was asked for, which no slot tells of while it never answered. */
static int name_the_one_planned(cJSON *names, const routing_session *session, const char *requested) {
    const char *provider = routing_plan_named_by(session->plan, requested);
    return provider == NULL || routing_is_listed(session->providers, provider) || service_push(names, cJSON_CreateString(provider));
}

/** Names the provider that listed the model before it left, or whose full id was asked for. */
static int name_the_one_that_listed(cJSON *names, const routing_session *session, const char *requested) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, session->gone) {
        const forebay_model_source left = {text_of(entry, "provider"), text_of(entry, "model")};
        if (requested[0] != '\0' && (model_id_means(requested, &left) || model_id_names(requested, left.provider))) {
            return service_push(names, cJSON_CreateString(text_of(entry, "provider")));
        }
    }
    return name_the_one_planned(names, session, requested);
}

static int name_every_mapped(cJSON *names, const routing_session *session) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, session->map) {
        if (!routing_is_reserved_slot(chain->string) && !name_absent(names, session, chain)) {
            return 0;
        }
    }
    return 1;
}

static int name_all(cJSON *names, const routing_session *session, const step_walk *walk) {
    if (routing_is_mapped(walk->chain)) {
        return name_absent(names, session, walk->chain);
    }
    if (!name_the_one_that_listed(names, session, walk->requested)) {
        return 0;
    }
    if (names->child == NULL && !name_absent(names, session, walk->chain)) {
        return 0;
    }
    if (names->child != NULL) {
        return 1;
    }
    return name_absent(names, session, session->gone) &&
           (cJSON_GetArraySize(session->providers) > 0 || name_every_mapped(names, session));
}

cJSON *routing_absent_providers(const routing_session *session, const step_walk *walk) {
    cJSON *names = cJSON_CreateArray();
    if (names != NULL && !name_all(names, session, walk)) {
        cJSON_Delete(names);
        return NULL;
    }
    return names;
}

char *routing_joined(const cJSON *names, const char *between) {
    char *text = routing_formatted("%s", names->child == NULL ? "" : names->child->valuestring);
    const cJSON *name = names->child == NULL ? NULL : names->child->next;
    for (; text != NULL && name != NULL; name = name->next) {
        char *longer = routing_formatted("%s%s%s", text, between, name->valuestring);
        spisor_memory_release(text);
        text = longer;
    }
    return text;
}

/** @implNote A picked model stays picked in the application, so choosing another one in the interface would change nothing. */
char *routing_other_model(const step_walk *walk) {
    if (!walk->is_picked) {
        return routing_formatted("choose another model in the interface, which %s opens", walk->interface_command);
    }
    return walk->pick_model == NULL ? routing_formatted("pick another model in the application's own list")
                                    : routing_formatted("pick another model with %s", walk->pick_model);
}

static int push_once(cJSON *names, const char *name) {
    return routing_is_listed(names, name) || service_push(names, cJSON_CreateString(name));
}

static int name_unlisted_from(const step_walk *walk, const cJSON *providers, int from, cJSON *models, cJSON *names) {
    for (int index = from; index < cJSON_GetArraySize(walk->chain); index++) {
        if (routing_walk_is_unlisted(walk, providers, index) &&
            (!push_once(models, routing_walk_model(walk, index)) || !push_once(names, routing_walk_provider(walk, index)))) {
            return 0;
        }
    }
    return 1;
}

/**
 * Collects the targets their running providers do not offer, but one the user took out meanwhile, unless there is no other; 0
 * when memory runs out.
 */
static int name_unlisted(const step_walk *walk, const cJSON *providers, cJSON *models, cJSON *names) {
    return name_unlisted_from(walk, providers, walk->is_taken_out ? 1 : 0, models, names) &&
           (models->child != NULL || name_unlisted_from(walk, providers, 0, models, names));
}

cJSON *routing_unlisted_providers(const step_walk *walk, const cJSON *providers) {
    cJSON *models = cJSON_CreateArray();
    cJSON *names = cJSON_CreateArray();
    int is_whole = models != NULL && names != NULL && name_unlisted(walk, providers, models, names);
    cJSON_Delete(models);
    if (!is_whole) {
        cJSON_Delete(names);
        return NULL;
    }
    return names;
}

static char *not_offered_message(const step_walk *walk, const cJSON *models, const cJSON *names) {
    int is_one = cJSON_GetArraySize(models) == 1;
    const forebay_model_source first = {cJSON_GetStringValue(names->child), cJSON_GetStringValue(models->child)};
    int is_itself = is_one && model_id_means(walk->requested, &first);
    char *gone = routing_joined(models, ", ");
    char *providers = routing_joined(names, ", ");
    char *other = routing_other_model(walk);
    char *message = gone == NULL || providers == NULL || other == NULL
                        ? NULL
                        : routing_formatted("%s %s chosen%s%s, but %s %s not offer %s: %s, then " ROUTING_SEND_AGAIN,
                                            gone, is_one ? "is" : "are", is_itself ? "" : " for ",
                                            is_itself ? "" : routing_walk_asked_for(walk), providers,
                                            cJSON_GetArraySize(names) == 1 ? "does" : "do", is_one ? "it" : "them",
                                            other);
    spisor_memory_release(other);
    spisor_memory_release(gone);
    spisor_memory_release(providers);
    return message;
}

cJSON *routing_not_offered_step(const step_walk *walk, const cJSON *providers) {
    cJSON *models = cJSON_CreateArray();
    cJSON *names = cJSON_CreateArray();
    char *message = models != NULL && names != NULL && name_unlisted(walk, providers, models, names)
                        ? not_offered_message(walk, models, names)
                        : NULL;
    cJSON *step = message == NULL ? NULL : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
    spisor_memory_release(message);
    cJSON_Delete(models);
    cJSON_Delete(names);
    return step;
}

/** What is wrong with the providers, as a sentence's subject and verb; NULL when memory runs out. */
static char *what_is_wrong(const routing_session *session, const cJSON *absent) {
    int count = cJSON_GetArraySize(absent);
    const char *yet = session->is_silent ? "" : " yet";
    if (count == 0 && session->is_unanswered) {
        return routing_formatted("a provider has not answered%s which models it serves", yet);
    }
    if (count == 0) {
        return routing_formatted("the provider this session had is not running");
    }
    char *names = routing_joined(absent, ", ");
    char *wrong = NULL;
    if (names != NULL && session->is_unanswered) {
        wrong = routing_formatted("the provider%s %s %s not answered%s which models %s", count == 1 ? "" : "s", names,
                                  count == 1 ? "has" : "have", yet, count == 1 ? "it serves" : "they serve");
    } else if (names != NULL) {
        wrong = routing_formatted("the provider%s %s %s not running", count == 1 ? "" : "s", names,
                                  count == 1 ? "is" : "are");
    }
    spisor_memory_release(names);
    return wrong;
}

static const char *first_way_out(const routing_session *session) {
    return !session->is_unanswered ? ROUTING_START_AGAIN
           : session->is_silent    ? "see why in the log, then " ROUTING_START_AGAIN
                                   : "try again shortly";
}

/** @implNote Only a provider that has not answered or not come yet may answer the same request a moment later. */
static cJSON *unserved_reply(int may_end_itself, const char *message) {
    return may_end_itself ? routing_reply_step("apiError", SERVICE_UNAVAILABLE, message)
                          : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
}

/**
 * Fills the verdict as the plan explains it, else as the `absent` providers do; 0 when memory runs out.
 *
 * @implNote One that is still to answer may serve the model, so it is waited for whatever became of the others.
 */
static int judge(const routing_session *session, const cJSON *absent, routing_plan_verdict *verdict) {
    if (!routing_plan_judge(session->plan, routing_session_saw_any(session), absent, verdict)) {
        return 0;
    }
    int is_asking = session->is_unanswered && !session->is_silent;
    if (verdict->wrong == NULL || (is_asking && !verdict->may_end_itself)) {
        spisor_memory_release(verdict->wrong);
        *verdict = (routing_plan_verdict){what_is_wrong(session, absent), first_way_out(session), is_asking, 0};
    }
    return verdict->wrong != NULL;
}

/** Whether the model is mapped to a provider this session was never to run, which starting again brings no nearer. */
static int is_mapped_to_nobody(const routing_session *session, const cJSON *absent) {
    return is_anything_mapped(session->map) && cJSON_GetArraySize(absent) > 0 && !session->is_unanswered &&
           cJSON_GetObjectItemCaseSensitive(session->plan, "unknown") == NULL && !routing_plan_holds(session->plan, absent);
}

/** How the user goes on without the providers they switched off, to free; NULL when memory runs out. */
static char *way_out_of_switched_off(const step_walk *walk, int count) {
    const char *which = count > 1 ? "one of them" : "it";
    char *other = routing_other_model(walk);
    char *way_out = other == NULL       ? NULL
                    : walk->is_picked ? routing_formatted("switch %s on again in the interface, which %s opens, or %s", which,
                                                            walk->interface_command, other)
                                        : routing_formatted("switch %s on again or %s", which, other);
    spisor_memory_release(other);
    return way_out;
}

/** How the user has another model answer than one mapped to a provider the session was never to run, to free. */
static char *other_target(const step_walk *walk, const cJSON *wording) {
    if (walk->is_picked) {
        return routing_other_model(walk);
    }
    char *place = routing_place_of_map(wording);
    char *way_out = place == NULL ? NULL : routing_formatted("map the model to another provider in %s", place);
    spisor_memory_release(place);
    return way_out;
}

/** What the user can do about what the verdict blames, to free; NULL when memory runs out. */
static char *way_out_of(const routing_session *session, const step_walk *walk, const cJSON *absent,
                        const routing_plan_verdict *verdict, const cJSON *wording) {
    if (verdict->switched_off > 0) {
        return way_out_of_switched_off(walk, verdict->switched_off);
    }
    if (verdict->may_end_itself || !is_mapped_to_nobody(session, absent)) {
        return routing_formatted("%s", verdict->way_out);
    }
    char *other = other_target(walk, wording);
    char *way_out = other == NULL ? NULL
                                  : routing_formatted("%s, then " ROUTING_SEND_AGAIN ", or enable %s, then " ROUTING_START_AGAIN, other,
                                                      cJSON_GetArraySize(absent) > 1 ? "one of them" : "it");
    spisor_memory_release(other);
    return way_out;
}

cJSON *routing_unserved_step(const routing_session *session, const step_walk *walk, const cJSON *absent,
                             const cJSON *wording) {
    routing_plan_verdict verdict = {NULL, NULL, 0, 0};
    char *way_out = judge(session, absent, &verdict) ? way_out_of(session, walk, absent, &verdict, wording) : NULL;
    char *message = way_out == NULL ? NULL
                                    : routing_formatted("%s, so nothing serves %s: %s", verdict.wrong,
                                                        routing_walk_asked_for(walk), way_out);
    spisor_memory_release(way_out);
    cJSON *step = message == NULL ? NULL : unserved_reply(verdict.may_end_itself, message);
    spisor_memory_release(verdict.wrong);
    spisor_memory_release(message);
    return step;
}

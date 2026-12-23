#include "routing_session.h"

#include "spisor/allocation.h"

#include <string.h>

#include "routing_resolve.h"
#include "routing_step_answer.h"

#define BAD_REQUEST 400
#define SERVICE_UNAVAILABLE 503

static const char *text_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name)->valuestring;
}

/** Whether the unanswered slot's one assignment says `state`. */
static int is_in_state(const cJSON *unanswered, const char *state) {
    return unanswered != NULL && unanswered->child != NULL && strcmp(text_of(unanswered->child, "model"), state) == 0;
}

routing_session routing_session_of(const cJSON *map, const cJSON *providers) {
    const cJSON *unreadable = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNREADABLE_SLOT);
    const cJSON *unanswered = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNANSWERED_SLOT);
    routing_session session = {map, providers, cJSON_GetObjectItemCaseSensitive(map, ROUTING_GONE_SLOT), NULL,
                               unanswered != NULL, is_in_state(unanswered, ROUTING_ASKING),
                               is_in_state(unanswered, ROUTING_SILENT)};
    if (unreadable != NULL) {
        session.unreadable = unreadable->child == NULL ? "" : text_of(unreadable->child, "model");
    }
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

int routing_session_is_bare(const routing_session *session) {
    return cJSON_GetArraySize(session->providers) == 0 && session->gone == NULL && session->unreadable == NULL &&
           !session->is_unanswered && !is_anything_mapped(session->map);
}

static int is_named_in(const cJSON *names, const char *name) {
    const cJSON *listed = NULL;
    cJSON_ArrayForEach(listed, names) {
        if (strcmp(listed->valuestring, name) == 0) {
            return 1;
        }
    }
    return 0;
}

int routing_session_runs_any(const routing_session *session, const cJSON *chain) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        if (is_named_in(session->providers, text_of(entry, "provider"))) {
            return 1;
        }
    }
    return 0;
}

int routing_session_is_settled(const routing_session *session, const step_walk *walk) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, walk->chain) {
        if (!is_named_in(session->providers, text_of(entry, "provider"))) {
            return 0;
        }
    }
    return routing_is_mapped(walk->chain) ||
           strcmp(routing_walk_entry_member(walk, 0, "model"), walk->requested) == 0;
}

cJSON *routing_unreadable_step(const routing_session *session, const cJSON *wording) {
    char *message = routing_formatted("no request is routed, since %s: repair it in %s and restart",
                                      session->unreadable, text_of(wording, "settingsFile"));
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
        const char *provider = text_of(entry, "provider");
        if (provider[0] != '\0' && !is_named_in(session->providers, provider) && !is_named_in(names, provider) &&
            !service_push(names, cJSON_CreateString(provider))) {
            return 0;
        }
    }
    return 1;
}

static int name_the_one_that_listed(cJSON *names, const routing_session *session, const char *requested) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, session->gone) {
        if (requested[0] != '\0' && strcmp(text_of(entry, "model"), requested) == 0) {
            return service_push(names, cJSON_CreateString(text_of(entry, "provider")));
        }
    }
    return 1;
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

/** The names as `alpha, beta`, or NULL when memory runs out. */
static char *joined(const cJSON *names) {
    char *text = routing_formatted("%s", names->child == NULL ? "" : names->child->valuestring);
    const cJSON *name = names->child == NULL ? NULL : names->child->next;
    for (; text != NULL && name != NULL; name = name->next) {
        char *longer = routing_formatted("%s, %s", text, name->valuestring);
        spisor_memory_release(text);
        text = longer;
    }
    return text;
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
    char *names = joined(absent);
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

static const char *first_way_out(const routing_session *session, const cJSON *absent) {
    if (session->is_unanswered) {
        return session->is_silent ? "see why in the log and restart" : "try again shortly";
    }
    return cJSON_GetArraySize(absent) > 1 ? "start one of them" : "start it";
}

/** @implNote Only a provider still within its wait may answer the same request a moment later. */
static cJSON *unserved_reply(const routing_session *session, const char *message) {
    int may_end_itself = session->is_unanswered && !session->is_silent;
    return may_end_itself ? routing_reply_step("apiError", SERVICE_UNAVAILABLE, message)
                          : routing_final_reply_step("apiError", SERVICE_UNAVAILABLE, message);
}

cJSON *routing_unserved_step(const routing_session *session, const step_walk *walk, const cJSON *absent,
                             const cJSON *wording) {
    int is_mapped = is_anything_mapped(session->map);
    char *wrong = what_is_wrong(session, absent);
    char *message =
        wrong == NULL
            ? NULL
            : routing_formatted("%s, so nothing serves %s: %s, or map the model to another provider%s in "
                                "routing.modelMap of %s and restart%s",
                                wrong, routing_walk_asked_for(walk), first_way_out(session, absent),
                                is_mapped ? " or remove its slot" : "", text_of(wording, "settingsFile"),
                                is_mapped ? "" : ", or restart without it");
    cJSON *step = message == NULL ? NULL : unserved_reply(session, message);
    spisor_memory_release(wrong);
    spisor_memory_release(message);
    return step;
}

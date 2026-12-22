#ifndef ROUTING_SESSION_H
#define ROUTING_SESSION_H

#include "routing_step_walk.h"

/**
 * What a session holds as a request arrives: the user's slots and the providers running, with what the slots routing
 * keeps for itself say: the providers that left, whether one offered has not answered, and why the stored map cannot
 * be read, NULL when it can. The members point into the call being answered.
 */
typedef struct routing_session {
    const cJSON *map;
    const cJSON *providers;
    const cJSON *gone;
    const char *unreadable;
    int is_unanswered;
} routing_session;

routing_session routing_session_of(const cJSON *map, const cJSON *providers);

/** Whether no provider runs, none was offered since the catalog was opened, and the user mapped nothing. */
int routing_session_is_bare(const routing_session *session);

/** Whether one of the chain's providers runs. */
int routing_session_runs_any(const routing_session *session, const cJSON *chain);

/** The reply to a request while the stored map cannot be read, saying why and where to repair it. */
cJSON *routing_unreadable_step(const routing_session *session, const cJSON *wording);

/** The reply to a request that carries a prompt no provider takes, in a session that keeps its prompts. */
cJSON *routing_kept_prompt_step(void);

/**
 * The names of the providers to blame for a model nothing serves, each once, or an empty list for none that has a
 * name: the chain's when the user chose it, else the one that listed the model before it left, else the chain's, else
 * every one that left and, with none running, every one the user mapped. NULL when memory runs out.
 */
cJSON *routing_absent_providers(const routing_session *session, const step_walk *walk);

/** The reply to a model none of the `absent` providers serves now, saying what is wrong and every way out. */
cJSON *routing_unserved_step(const routing_session *session, const step_walk *walk, const cJSON *absent,
                             const cJSON *wording);

#endif

#ifndef ROUTING_SESSION_H
#define ROUTING_SESSION_H

#include "routing_step_walk.h"

/**
 * What a session holds as a request arrives: the user's slots and the providers running, with what the slots routing
 * keeps for itself say: the providers that left, whether one offered has not answered, whether an open round asks it, the
 * round closed before its answer came or it is past its wait, whether the map the user just changed names a model an open round may still list, why the stored map cannot be read, NULL when it can, and the plan of its providers (routing_plan.h),
 * NULL while the step did not ask for it, whether the user chose no model at all, and why that cannot be told, NULL when it can.
 * The members point into the call being answered.
 */
typedef struct routing_session {
    const cJSON *map;
    const cJSON *providers;
    const cJSON *gone;
    const char *unreadable;
    int is_unanswered;
    int is_asking;
    int is_late;
    int is_silent;
    int is_map_ahead;
    const cJSON *plan;
    int is_unchosen;
    const char *doubt;
} routing_session;

routing_session routing_session_of(const cJSON *map, const cJSON *providers, const cJSON *plan);

/** Whether the session has a provider of its own to tell of: one that runs, left or has not answered. */
int routing_session_saw_any(const routing_session *session);

/**
 * Whether no provider runs, none was offered since the catalog was opened, and the user mapped nothing: all a step can
 * tell without the plan, which decides then.
 */
int routing_session_is_bare(const routing_session *session);

/** Whether the user mapped a slot to the application's own login, at any place. */
int routing_session_maps_own_login(const routing_session *session);

/**
 * Whether no answer still awaited could change by whom the walk's chain serves: every provider of it runs and offers its model, and the user
 * chose it or asked by its full id, since a model's own id another provider may be about to offer too.
 */
int routing_session_is_settled(const routing_session *session, const step_walk *walk, int is_users_choice);

/** The names one behind the other, `between` two of them; to free, NULL when memory runs out. */
char *routing_joined(const cJSON *names, const char *between);

/** How the user comes to another model, as a sentence goes on after a colon; to free, NULL when memory runs out. */
char *routing_other_model(const step_walk *walk);

/** The names of the running providers that do not offer the chain's target of theirs, each once; NULL when memory runs out. */
cJSON *routing_unlisted_providers(const step_walk *walk, const cJSON *providers);

/** The reply to a model whose chosen targets are gone though their providers run, naming them and what the user can do. */
cJSON *routing_not_offered_step(const step_walk *walk, const cJSON *providers);

/** Where the user maps a model, as `in` wants it: the settings file's setting, else the interface; freed, NULL out of memory. */
char *routing_place_of_map(const cJSON *wording);

/** The reply to a request while the stored map cannot be read, saying why and where to repair it. */
cJSON *routing_unreadable_step(const char *why, const cJSON *wording);

/** The reply to a prompt while it cannot be told whether a model is chosen: `why`, which says what to do about it, and where. */
cJSON *routing_doubtful_step(const char *why, const cJSON *wording);

/** The reply to a request that carries a prompt no provider takes, in a session that keeps its prompts. */
cJSON *routing_kept_prompt_step(void);

/**
 * The names of the providers to blame for a model nothing serves, each once, or an empty list for none that has a
 * name: the chain's when the user chose it, else the one that listed the model before it left, else the chain's, else
 * every one that left and, with none running, every one the user mapped. NULL when memory runs out.
 */
cJSON *routing_absent_providers(const routing_session *session, const step_walk *walk);

/**
 * The reply to a model none of the `absent` providers serves now, saying what is wrong, in the plan's words where it knows
 * more, and every way out.
 */
cJSON *routing_unserved_step(const routing_session *session, const step_walk *walk, const cJSON *absent,
                             const cJSON *wording);

#endif

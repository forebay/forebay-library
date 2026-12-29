#ifndef ROUTING_PLAN_H
#define ROUTING_PLAN_H

#include "cJSON.h"

/**
 * @file
 * What the host tells of the providers a session was to run, as a step carries it: {unknown?, unknownFix?, planned: [{id, serving,
 * awaited, next, off, unwanted, reason}]} (forebay_session_plan), NULL while the step did not ask for it.
 */

/** Whether the plan is known and holds no provider of this session, those enabled for the next one left out. */
int routing_plan_is_empty(const cJSON *plan);

/** Whether the plan is known to hold no provider at all, none enabled for the next session either. */
int routing_plan_names_nobody(const cJSON *plan);

/** Whether one of its providers may still come; one that serves counts as such until the session `saw_any` provider. */
int routing_plan_awaits(const cJSON *plan, int saw_any);

/** What brings back a provider that this session goes on without, as nothing a user does in one of its windows would. */
#define ROUTING_START_AGAIN "close every window and start again"

/** What a changed model map needs, which a session reads again at every request. */
#define ROUTING_SEND_AGAIN "send the prompt again"

/** Whether the user switched off one of the providers named, an array of texts. */
int routing_plan_switched_off(const cJSON *plan, const cJSON *names);

/** The planned provider whose name the id begins with as a full id does (model_id.h), NULL for none. */
const char *routing_plan_named_by(const cJSON *plan, const char *id);

/** Whether one of the providers named, an array of texts, is in the plan. */
int routing_plan_holds(const cJSON *plan, const cJSON *names);

/**
 * How the plan explains that nothing serves a model: `wrong`, a sentence's subject and verb, freed, the way out it leaves
 * the user, whether another try may end it, and how many of the blamed the user switched off, 0 when they are not blamed
 * for that. `wrong` is NULL when it explains nothing the caller does not know.
 */
typedef struct routing_plan_verdict {
    char *wrong;
    const char *way_out;
    int may_end_itself;
    int switched_off;
} routing_plan_verdict;

/**
 * Blames whichever provider may still come, else those switched off, else those that will not, else a plan that cannot be told: the last only with
 * no other sign of a provider, `saw_any` 0 and `absent`, the names to blame without a plan, empty. Of the `absent` ones
 * only those are blamed when the plan holds any, and none that will not come when it holds none. 0 when memory runs out.
 */
int routing_plan_judge(const cJSON *plan, int saw_any, const cJSON *absent, routing_plan_verdict *verdict);

/** How to use the providers enabled for the next session, as a further way out, empty for none; NULL out of memory. */
char *routing_plan_of_next(const cJSON *plan);

#endif

#ifndef ROUTING_HELD_H
#define ROUTING_HELD_H

#include "routing_session.h"
#include "routing_step_walk.h"

/**
 * @file
 * A model asked for by its own id stays with the provider that served it last, which routing_servers.h knows: while the
 * session may still have that one, no other provider that offers the same id is sent the prompt.
 */

/** Has it count for the walk who served the model it asks for last. */
void routing_held_recall(step_walk *walk);

/**
 * The step's answer with, as `learned`, that the entry last called answered ({model, provider, plugin?, at, isUnread?}), `report`
 * naming its plugin, unless a slot or a full id chose it; NULL, the answer freed, when memory runs out.
 */
cJSON *routing_held_learned(const step_walk *walk, const cJSON *report, cJSON *answer);

/** The provider that served the model last, NULL for nobody known and for the one that is the chain's first. */
const char *routing_held_before(const step_walk *walk);

/** Whether the chain's first is the one that served the model last. */
int routing_held_is_first(const step_walk *walk);

/** The one of `ids`, the full ids of a model several providers offer, that means the running one that served it last; NULL for none. */
const char *routing_held_among(const step_walk *walk, const cJSON *ids, const cJSON *providers);

/** Whether that provider is none of those that run, so that only the plan tells whether the session has it. */
int routing_held_is_missing(const step_walk *walk, const routing_session *session);

/** Whether the plan holds it, neither switched off nor unwanted by now, or cannot be told. */
int routing_held_is_planned(const step_walk *walk, const routing_session *session);

/**
 * Whether the provider that served the model last may be one that does not run, for a chain whose first is the only one to offer it: the
 * plan holds more than one or one that is down, or cannot be told, or one may still answer.
 */
int routing_held_may_be_missing(const routing_session *session);

/** The reply to a prompt while such a provider is held to, naming it and the one that offers the id too; NULL when memory runs out. */
cJSON *routing_held_step(const step_walk *walk, const routing_session *session);

#endif

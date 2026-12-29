#ifndef ROUTING_FULL_ID_H
#define ROUTING_FULL_ID_H

#include <stddef.h>

#include "cJSON.h"

/**
 * @file
 * Whether an id is to be read as a provider's name, a colon and that provider's model (model_id.h), by what is known of the
 * providers. Such an id means that provider alone, also where another's model or a name of the application's own reads the same.
 */

/**
 * The providers an id may name: `known` those that answered or left, `count` of them, `map` the user's slots and `plan` the
 * session's (routing_plan.h), NULL while the step was not handed it, and whether one is still to say its name. All is
 * borrowed but the list.
 */
typedef struct routing_full_ids {
    const char **known;
    size_t count;
    const cJSON *map;
    const cJSON *plan;
    int is_one_unnamed;
} routing_full_ids;

/** Reads the providers of `models` and of the slots `map` as the catalog answers it; 0 when memory runs out. */
int routing_full_ids_open(routing_full_ids *ids, const cJSON *models, const cJSON *map, const cJSON *plan);
void routing_full_ids_close(routing_full_ids *ids);

/** Whether the id names a provider that answered or left, so it is read as nothing but that one's. */
int routing_full_ids_reads(const routing_full_ids *ids, const char *id);

/**
 * Whether the id is a provider's rather than a name of the application's own: it names one that answered or left, stands in
 * a slot or is planned, or one is still to say its name, which may be this one.
 */
int routing_full_ids_may_read(const routing_full_ids *ids, const char *id);

/** Whether only the plan, which the step was not handed, can tell that. */
int routing_full_ids_needs_plan(const routing_full_ids *ids, const char *id);

#endif

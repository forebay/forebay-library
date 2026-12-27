#ifndef ROUTING_UNSURE_H
#define ROUTING_UNSURE_H

#include "routing_step_walk.h"

/**
 * @file
 * What the user is told of a model id that does not say for sure whose model it means. A full id (model_id.h) is named as a way
 * out only where the application lists it or takes one it does not list.
 */

/** The full id of the first entry as a way out that another one follows, empty where the application takes none; to free. */
char *routing_way_by_full_id(const step_walk *walk);

/** The reply to a plain id while another provider may still answer that it offers the model too; NULL when memory runs out. */
cJSON *routing_unsure_step(const step_walk *walk);

/** Tells who answers a plain id while a provider that failed or is silent may offer the model too; 0 when memory runs out. */
int routing_raise_unsure(step_walk *walk);

/**
 * The reply to an id that means the models of two providers, whose full ids are `ids`, by the slots of the user's when
 * `resolution` says so; NULL when memory runs out.
 */
cJSON *routing_either_step(const step_walk *walk, const cJSON *ids, const cJSON *resolution, const cJSON *wording);

#endif

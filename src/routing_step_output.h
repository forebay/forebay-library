#ifndef ROUTING_STEP_OUTPUT_H
#define ROUTING_STEP_OUTPUT_H

#include "cJSON.h"

/**
 * Gives each entry of `chain` the `output` its call provider step carries: its model's limit in `catalog`, else the
 * `defaultOutput` of `profile`, left out when neither has one. The walk keeps it, since a later step reads no catalog.
 * With `lowers_replies`, as in a session whose map holds the application's own login, a provider's entry also gets
 * `mostOutput` (forebay_step_answer): the application is then told of no shorter reply for a small model. Answers 0 when memory runs out.
 */
int routing_chain_take_outputs(cJSON *chain, const cJSON *catalog, const cJSON *profile, int lowers_replies);

#endif

#ifndef ROUTING_RESOLVE_H
#define ROUTING_RESOLVE_H

#include "routing_support.h"

/** The profile members routing_resolution reads, for routing_read_profile. */
#define ROUTING_RESOLUTION_NEEDS (NEEDS_NATIVE_PATTERN | NEEDS_UNSERVED_PATTERN)

/**
 * {chain, notices} for the requested model, or NULL with refusal filled when a profile pattern is refused,
 * or with it clear when memory runs out.
 */
cJSON *routing_resolution(const routing_profile *profile, const cJSON *map, const cJSON *models, const char *requested,
                          routing_refusal *refusal);

/** A chain of the one gone provider that listed the requested model, empty for none; NULL when memory runs out. */
cJSON *routing_gone_chain(const cJSON *map, const char *requested);

/** Whether the user, not routing, chose the resolved chain, whose primary is then no derived one. */
int routing_is_mapped(const cJSON *chain);

spisor_status routing_resolve_call(const cJSON *argument, service_reply *reply);

#endif

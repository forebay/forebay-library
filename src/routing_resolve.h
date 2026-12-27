#ifndef ROUTING_RESOLVE_H
#define ROUTING_RESOLVE_H

#include "forebay/routing.h"
#include "routing_support.h"

/** The profile members routing_resolution reads, for routing_read_profile. */
#define ROUTING_RESOLUTION_NEEDS (NEEDS_NATIVE_PATTERN | NEEDS_UNSERVED_PATTERN | NEEDS_TIER_NAMES)

/** A model map and a catalog, read once to resolve any number of models over them; the tier lists are the profile's, borrowed. */
typedef struct routing_resolver {
    cJSON *map;
    cJSON *catalog;
    /** Whose model each entry of `catalog` is, borrowed from it. */
    forebay_model_source *offers;
    size_t offer_count;
    routing_pattern *native;
    const cJSON *tier_order;
    const cJSON *tier_fallback;
} routing_resolver;

/** 1 with `resolver` open, to be closed; 0 with it empty, as routing_resolution answers NULL. */
int routing_open_resolver(const routing_profile *profile, const cJSON *map, const cJSON *models,
                          routing_resolver *resolver, routing_refusal *refusal);
void routing_close_resolver(routing_resolver *resolver);

/** What routing_resolution answers for `requested`, NULL when memory runs out. */
cJSON *routing_resolved_by(const routing_resolver *resolver, const char *requested);

/**
 * {chain, notices, isOffered, isNative} for the requested model, `isOffered` true for one served as itself, no slot serving
 * it, and `isNative` for one of the application's own, any when the profile declares no pattern of them. An id that means the
 * models of two providers has an empty chain and `either`, the ids they are listed under, which no other answer holds. Or
 * NULL with refusal filled when a profile pattern is refused, or with it clear when memory runs out.
 */
cJSON *routing_resolution(const routing_profile *profile, const cJSON *map, const cJSON *models, const char *requested,
                          routing_refusal *refusal);

/** Whether the user, not routing, chose the resolved chain, whose primary is then no derived one. */
int routing_is_mapped(const cJSON *chain);

spisor_status routing_resolve_call(const cJSON *argument, service_reply *reply);

#endif

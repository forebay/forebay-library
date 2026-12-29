#ifndef ROUTING_RESOLVE_H
#define ROUTING_RESOLVE_H

#include "forebay/routing.h"
#include "routing_full_id.h"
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
    routing_full_ids full_ids;
    routing_pattern *native;
    const cJSON *tier_order;
    const cJSON *tier_fallback;
} routing_resolver;

/**
 * `map` is as the catalog answers it, and `plan` the session's (routing_plan.h), NULL for none handed; they and `models` have
 * to outlive the resolver. 1 with `resolver` open, to be closed; 0 with it empty, as routing_resolution answers NULL.
 */
int routing_open_resolver(const routing_profile *profile, const cJSON *map, const cJSON *models, const cJSON *plan,
                          routing_resolver *resolver, routing_refusal *refusal);
void routing_close_resolver(routing_resolver *resolver);

/** What routing_resolution answers for `requested`, NULL when memory runs out. */
cJSON *routing_resolved_by(const routing_resolver *resolver, const char *requested);

/**
 * {chain, notices, isOffered, isPicked, isNative, isChosenTwice, needsPlan} for the requested model, `isOffered` true for one
 * served as itself, no slot serving it, and `isNative` for one of the application's own, any when the profile declares no
 * pattern of them. An id that means the models of two providers has an empty chain and `either`, their full ids, which no other
 * answer holds, `isChosenTwice` true when two slots of the user's hold them. `needsPlan` is true for one of the application's
 * own that may be the full id of a provider only the plan names. Or NULL with refusal filled when a profile pattern is refused, or with it clear when memory runs out.
 */
cJSON *routing_resolution(const routing_profile *profile, const cJSON *map, const cJSON *models, const cJSON *plan,
                          const char *requested, routing_refusal *refusal);

/** Whether the user, not routing, chose the resolved chain, whose primary is then no derived one. */
int routing_is_mapped(const cJSON *chain);

spisor_status routing_resolve_call(const cJSON *argument, service_reply *reply);

#endif

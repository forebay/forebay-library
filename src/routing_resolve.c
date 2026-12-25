#include "routing_resolve.h"

#include <string.h>

#include "ascii_case.h"

#define NOTICE_HEALED "healed"

typedef struct resolution {
    const cJSON *chain;
    cJSON *owned_chain;
    int healed;
    /** Whether a model no slot holds answers itself. */
    int is_offered;
    int is_picked;
} resolution;

/** The map with every chain as a list, without the slots routing keeps for itself, which serve nothing. */
static cJSON *normalized_map(const cJSON *map) {
    cJSON *normalized = cJSON_CreateObject();
    const cJSON *chain = NULL;
    if (normalized == NULL) {
        return NULL;
    }
    cJSON_ArrayForEach(chain, map) {
        if (!routing_is_reserved_slot(chain->string) &&
            !service_add(normalized, chain->string, routing_normalize_chain(chain))) {
            cJSON_Delete(normalized);
            return NULL;
        }
    }
    return normalized;
}

static int primary_is_derived(const cJSON *chain) {
    return chain != NULL && chain->child != NULL &&
           cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(chain->child, "derived"));
}

int routing_is_mapped(const cJSON *chain) {
    return cJSON_GetArraySize(chain) > 0 && !primary_is_derived(chain);
}

/** How much a slot's chain counts among those whose name an id contains: the user's choice, routing's own, none. */
static int weight_of(const cJSON *chain) {
    return routing_is_mapped(chain) ? 2 : cJSON_GetArraySize(chain) > 0;
}

static int is_closer_slot(const cJSON *chain, const cJSON *closest) {
    if (closest == NULL || weight_of(chain) != weight_of(closest)) {
        return closest == NULL || weight_of(chain) > weight_of(closest);
    }
    return strlen(chain->string) > strlen(closest->string);
}

/** The slot whose name the id contains, ignoring case: one the user filled first, then the longest name. */
static const char *slot_for_model(const cJSON *map, const char *requested) {
    const cJSON *closest = NULL;
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        if (strcmp(chain->string, ROUTING_DEFAULT_SLOT) != 0 &&
            service_contains_ignoring_case(requested, chain->string) && is_closer_slot(chain, closest)) {
            closest = chain;
        }
    }
    return closest == NULL ? ROUTING_DEFAULT_SLOT : closest->string;
}

static const cJSON *catalog_entry_for(const cJSON *catalog, const char *requested) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, catalog) {
        if (strcmp(cJSON_GetObjectItemCaseSensitive(entry, "model")->valuestring, requested) == 0) {
            return entry;
        }
    }
    return NULL;
}

static cJSON *single_chain(const cJSON *entry) {
    cJSON *chain = cJSON_CreateArray();
    if (chain == NULL || !service_push(chain, routing_assignment(
                                                  cJSON_GetObjectItemCaseSensitive(entry, "provider")->valuestring,
                                                  cJSON_GetObjectItemCaseSensitive(entry, "model")->valuestring,
                                                  cJSON_GetObjectItemCaseSensitive(entry, "name")->valuestring, 0))) {
        cJSON_Delete(chain);
        return NULL;
    }
    return chain;
}

static int matches_native(const routing_pattern *native, const char *requested) {
    return native != NULL && routing_pattern_find(native, requested, NULL, NULL);
}

static int names_a_slot(const cJSON *map, const char *requested) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        if (ascii_equals_ignoring_case(chain->string, requested)) {
            return 1;
        }
    }
    return 0;
}

static int names_a_tier(const cJSON *tiers, const char *requested) {
    const cJSON *tier = NULL;
    cJSON_ArrayForEach(tier, tiers) {
        if (cJSON_IsString(tier) && ascii_equals_ignoring_case(tier->valuestring, requested)) {
            return 1;
        }
    }
    return 0;
}

/**
 * Whether the user picked the model by its id, as they do where the models are listed.
 *
 * @implNote The application asks by its own names without the user having picked one, and a window by those of the slots it is
 * handed, which are tiers the map need not hold any more. A provider may list a model under such a name too, which then keeps
 * the application's meaning.
 */
static int is_picked(const routing_resolver *resolver, const char *requested) {
    return requested[0] != '\0' && !matches_native(resolver->native, requested) && !names_a_slot(resolver->map, requested) &&
           !names_a_tier(resolver->tier_order, requested) && !names_a_tier(resolver->tier_fallback, requested);
}

/**
 * Copies the chain from its model `picked` on into `taken`, nothing of one that does not hold it and never the own login, which
 * answers no picked model; 0 when memory runs out.
 */
static int take_from_picked(cJSON *taken, const cJSON *chain, const char *picked) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        const char *model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "model"));
        int is_reached = cJSON_GetArraySize(taken) > 0 || (model != NULL && strcmp(model, picked) == 0);
        if (is_reached && !routing_is_own_login(entry) && !service_push(taken, cJSON_Duplicate(entry, 1))) {
            return 0;
        }
    }
    return 1;
}

/** The picked model and what the user put behind it in the first chain of theirs that holds it, empty for none. */
static cJSON *chain_from_picked(const cJSON *map, const char *picked) {
    cJSON *taken = cJSON_CreateArray();
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        if (taken == NULL || cJSON_GetArraySize(taken) > 0) {
            break;
        }
        if (routing_is_mapped(chain) && !take_from_picked(taken, chain, picked)) {
            cJSON_Delete(taken);
            return NULL;
        }
    }
    return taken;
}

/** @implNote No slot stands in for a picked model that is gone, so its chain is empty then. */
static int resolve_picked(const cJSON *map, const cJSON *catalog, const char *picked, resolution *resolved) {
    const cJSON *offered = catalog_entry_for(catalog, picked);
    resolved->is_picked = 1;
    resolved->owned_chain = chain_from_picked(map, picked);
    if (resolved->owned_chain != NULL && resolved->owned_chain->child == NULL && offered != NULL) {
        cJSON_Delete(resolved->owned_chain);
        resolved->owned_chain = single_chain(offered);
        resolved->is_offered = 1;
    }
    resolved->chain = resolved->owned_chain;
    return resolved->owned_chain != NULL;
}

/**
 * A picked model answers itself; any other name goes to the closest slot whose name it holds, when that is filled, else to the
 * default.
 */
static int resolve_chain(const routing_resolver *resolver, const char *requested, resolution *resolved) {
    const cJSON *map = resolver->map;
    *resolved = (resolution){NULL, NULL, 0, 0, 0};
    if (is_picked(resolver, requested)) {
        return resolve_picked(map, resolver->catalog, requested, resolved);
    }
    const cJSON *chosen = cJSON_GetObjectItemCaseSensitive(map, slot_for_model(map, requested));
    resolved->chain = cJSON_GetArraySize(chosen) > 0 ? chosen : cJSON_GetObjectItemCaseSensitive(map, ROUTING_DEFAULT_SLOT);
    resolved->healed = primary_is_derived(resolved->chain);
    return 1;
}

static int add_notices(cJSON *result, const resolution *resolved) {
    cJSON *notices = cJSON_CreateArray();
    if (notices == NULL) {
        return 0;
    }
    if (resolved->healed && !service_push(notices, cJSON_CreateString(NOTICE_HEALED))) {
        cJSON_Delete(notices);
        return 0;
    }
    return service_add(result, "notices", notices);
}

static cJSON *answer_for(const resolution *resolved, int is_native) {
    cJSON *result = cJSON_CreateObject();
    if (result == NULL ||
        !service_add(result, "chain",
                     resolved->chain == NULL ? cJSON_CreateArray() : cJSON_Duplicate(resolved->chain, 1)) ||
        !add_notices(result, resolved) ||
        cJSON_AddBoolToObject(result, "isOffered", resolved->is_offered) == NULL ||
        cJSON_AddBoolToObject(result, "isPicked", resolved->is_picked) == NULL ||
        cJSON_AddBoolToObject(result, "isNative", is_native) == NULL) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static int compile_native_pattern(const routing_profile *profile, routing_pattern **native, routing_refusal *refusal) {
    refusal->refused = 0;
    *native = NULL;
    if (profile->native_model_pattern == NULL || profile->native_model_pattern[0] == '\0') {
        return 1;
    }
    *native = routing_compile_profile_pattern("native_model_pattern", profile->native_model_pattern, 0, refusal);
    return *native != NULL;
}

int routing_open_resolver(const routing_profile *profile, const cJSON *map, const cJSON *models,
                          routing_resolver *resolver, routing_refusal *refusal) {
    *resolver = (routing_resolver){NULL, NULL, NULL, NULL, NULL};
    resolver->tier_order = profile->tier_order;
    resolver->tier_fallback = profile->tier_fallback;
    routing_pattern *unserved = NULL;
    if (compile_native_pattern(profile, &resolver->native, refusal) &&
        routing_compile_unserved_pattern(profile, &unserved, refusal)) {
        resolver->map = normalized_map(map);
        resolver->catalog = routing_catalog(models, unserved);
    }
    routing_pattern_free(unserved);
    if (resolver->map == NULL || resolver->catalog == NULL) {
        routing_close_resolver(resolver);
        return 0;
    }
    return 1;
}

void routing_close_resolver(routing_resolver *resolver) {
    cJSON_Delete(resolver->map);
    cJSON_Delete(resolver->catalog);
    routing_pattern_free(resolver->native);
    *resolver = (routing_resolver){NULL, NULL, NULL, NULL, NULL};
}

cJSON *routing_resolved_by(const routing_resolver *resolver, const char *requested) {
    const routing_pattern *native = resolver->native;
    int is_native = native == NULL || matches_native(native, requested);
    resolution resolved;
    if (!resolve_chain(resolver, requested, &resolved)) {
        return NULL;
    }
    cJSON *result = answer_for(&resolved, is_native);
    cJSON_Delete(resolved.owned_chain);
    return result;
}

cJSON *routing_resolution(const routing_profile *profile, const cJSON *map, const cJSON *models, const char *requested,
                          routing_refusal *refusal) {
    routing_resolver resolver;
    if (!routing_open_resolver(profile, map, models, &resolver, refusal)) {
        return NULL;
    }
    cJSON *result = routing_resolved_by(&resolver, requested);
    routing_close_resolver(&resolver);
    return result;
}

static spisor_status answer_call(const cJSON *profile_json, const cJSON *map, const cJSON *models,
                                 const char *requested, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    routing_profile profile;
    if (!routing_read_profile(profile_json, ROUTING_RESOLUTION_NEEDS, &profile, reply, &status)) {
        return status;
    }
    routing_refusal refusal = {0, "", NULL};
    cJSON *result = routing_resolution(&profile, map, models, requested, &refusal);
    return result == NULL ? routing_answer_refusal(&refusal, reply) : service_answer(result, reply);
}

spisor_status routing_resolve_call(const cJSON *argument, service_reply *reply) {
    return answer_call(cJSON_GetObjectItemCaseSensitive(argument, "profile"),
                       cJSON_GetObjectItemCaseSensitive(argument, "map"),
                       cJSON_GetObjectItemCaseSensitive(argument, "models"),
                       cJSON_GetObjectItemCaseSensitive(argument, "requestedModel")->valuestring, reply);
}

#include "routing_resolve.h"

#include <string.h>

#define NOTICE_SWITCHED "model_switched"
#define NOTICE_HEALED "healed"

typedef struct resolution {
    const cJSON *chain;
    cJSON *owned_chain;
    int switched;
    int healed;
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

/**
 * The first chain that holds the model `requested`; not one of the own login for a name that login answers itself, which a
 * provider's model of the same name would else lead to it.
 */
static const cJSON *chain_serving_model(const cJSON *map, const char *requested, int is_native) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        const cJSON *assignment = NULL;
        if (is_native && routing_holds_own_login(chain)) {
            continue;
        }
        cJSON_ArrayForEach(assignment, chain) {
            const char *model = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(assignment, "model"));
            if (model != NULL && strcmp(model, requested) == 0) {
                return chain;
            }
        }
    }
    return NULL;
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

static const cJSON *slot_chain_or_default(const cJSON *map, const char *slot) {
    const cJSON *chain = cJSON_GetObjectItemCaseSensitive(map, slot);
    if (cJSON_GetArraySize(chain) > 0) {
        return chain;
    }
    return cJSON_GetObjectItemCaseSensitive(map, ROUTING_DEFAULT_SLOT);
}

/** The chain already serving the exact id, unless it is routing's own and the user filled a slot for the id. */
static const cJSON *chain_for_exact_id(const cJSON *map, const char *requested, int is_native) {
    const cJSON *serving = requested[0] == '\0' ? NULL : chain_serving_model(map, requested, is_native);
    const cJSON *slot = cJSON_GetObjectItemCaseSensitive(map, slot_for_model(map, requested));
    int is_overruled = primary_is_derived(serving) && strcmp(slot_for_model(map, requested), ROUTING_DEFAULT_SLOT) != 0 &&
                       routing_is_mapped(slot);
    return is_overruled ? slot : serving;
}

/**
 * Whether a model of the id that a provider offers is served as itself, `slot` being the slot the id leads to.
 *
 * @implNote The application asks by its own names without the user having picked one, so such a name that leads to a slot nobody
 * filled goes on to the default. Any other id was picked where the models are listed, whatever slot's name it holds.
 */
static int is_served_as_itself(const cJSON *map, const char *slot, const char *requested, const routing_pattern *native) {
    int is_filled = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(map, slot)) > 0;
    return requested[0] != '\0' &&
           (strcmp(slot, ROUTING_DEFAULT_SLOT) == 0 || (!is_filled && !matches_native(native, requested)));
}

/**
 * The four steps in order: a chain already serving the exact model id; the closest slot whose name
 * the id contains, when it is filled; a model a provider offers, served as itself; the default chain.
 *
 * @implNote Reaching the default slot for a model nobody offers is announced as a switch unless
 * the profile says the id is the application's own.
 */
static int resolve_chain(const cJSON *map, const cJSON *catalog, const char *requested,
                         int is_native, const routing_pattern *native, resolution *resolved) {
    resolved->chain = chain_for_exact_id(map, requested, is_native);
    resolved->owned_chain = NULL;
    resolved->switched = 0;
    resolved->healed = 0;
    if (resolved->chain == NULL) {
        const char *slot = slot_for_model(map, requested);
        const cJSON *offered = is_served_as_itself(map, slot, requested, native) ? catalog_entry_for(catalog, requested) : NULL;
        if (offered != NULL) {
            resolved->owned_chain = single_chain(offered);
            resolved->chain = resolved->owned_chain;
            return resolved->owned_chain != NULL;
        }
        resolved->switched = strcmp(slot, ROUTING_DEFAULT_SLOT) == 0 && requested[0] != '\0' && !matches_native(native, requested);
        resolved->chain = slot_chain_or_default(map, slot);
    }
    resolved->healed = primary_is_derived(resolved->chain);
    return 1;
}

static int add_notices(cJSON *result, const resolution *resolved) {
    cJSON *notices = cJSON_CreateArray();
    if (notices == NULL) {
        return 0;
    }
    if ((resolved->switched && !service_push(notices, cJSON_CreateString(NOTICE_SWITCHED))) ||
        (resolved->healed && !service_push(notices, cJSON_CreateString(NOTICE_HEALED)))) {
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
        cJSON_AddBoolToObject(result, "isOffered", resolved->owned_chain != NULL) == NULL ||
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
    *resolver = (routing_resolver){NULL, NULL, NULL};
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
    *resolver = (routing_resolver){NULL, NULL, NULL};
}

cJSON *routing_resolved_by(const routing_resolver *resolver, const char *requested) {
    const routing_pattern *native = resolver->native;
    int is_native = native == NULL || matches_native(native, requested);
    resolution resolved;
    if (!resolve_chain(resolver->map, resolver->catalog, requested, is_native, native, &resolved)) {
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

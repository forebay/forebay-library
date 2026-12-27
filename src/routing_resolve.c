#include "routing_resolve.h"

#include <string.h>

#include "ascii_case.h"
#include "model_id.h"
#include "spisor/allocation.h"

#define NOTICE_HEALED "healed"

typedef struct resolution {
    const cJSON *chain;
    cJSON *owned_chain;
    int healed;
    /** Whether a model no slot holds answers itself. */
    int is_offered;
    int is_picked;
    /** The ids to pick from for one that means two models, NULL for any other. */
    cJSON *either;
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

/** Whose model an entry of a chain or of the catalog is, borrowed from it; both NULL for the own login. */
static forebay_model_source source_of(const cJSON *entry) {
    const forebay_model_source source = {cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "provider")),
                                         cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "model"))};
    return source;
}

static int is_model_named(const forebay_model_source *source, const char *id) {
    return source->model != NULL && strcmp(source->model, id) == 0;
}

static int is_model_of_full_id(const forebay_model_source *source, const char *id) {
    return source->provider != NULL && source->model != NULL && model_id_is_full(id, source);
}

typedef int (*source_test)(const forebay_model_source *source, const char *id);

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

static int is_full_id(const routing_resolver *resolver, const char *requested) {
    const cJSON *chain = NULL;
    const cJSON *entry = NULL;
    for (size_t index = 0; index < resolver->offer_count; index++) {
        if (model_id_is_full(requested, &resolver->offers[index])) {
            return 1;
        }
    }
    cJSON_ArrayForEach(chain, resolver->map) {
        cJSON_ArrayForEach(entry, chain) {
            const forebay_model_source source = source_of(entry);
            if (is_model_of_full_id(&source, requested)) {
                return 1;
            }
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
    return requested[0] != '\0' && !names_a_slot(resolver->map, requested) && !names_a_tier(resolver->tier_order, requested) &&
           !names_a_tier(resolver->tier_fallback, requested) &&
           (!matches_native(resolver->native, requested) || is_full_id(resolver, requested));
}

/**
 * Copies the chain from its model `picked` on into `taken`, nothing of one that does not hold it and never the own login, which
 * answers no picked model; 0 when memory runs out.
 */
static int take_from_picked(cJSON *taken, const cJSON *chain, const char *picked, source_test is_it) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        const forebay_model_source source = source_of(entry);
        int is_reached = cJSON_GetArraySize(taken) > 0 || is_it(&source, picked);
        if (is_reached && !routing_is_own_login(entry) && !service_push(taken, cJSON_Duplicate(entry, 1))) {
            return 0;
        }
    }
    return 1;
}

/** The picked model and what the user put behind it in the first chain of theirs that holds it, empty for none. */
static cJSON *chain_from_picked(const cJSON *map, const char *picked, source_test is_it) {
    cJSON *taken = cJSON_CreateArray();
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        if (taken == NULL || cJSON_GetArraySize(taken) > 0) {
            break;
        }
        if (routing_is_mapped(chain) && !take_from_picked(taken, chain, picked, is_it)) {
            cJSON_Delete(taken);
            return NULL;
        }
    }
    return taken;
}

/** What the user put in their slots for the picked id, empty for nothing: read as a full id first, then as a model's own. */
static cJSON *chosen_chain(const cJSON *map, const char *picked) {
    cJSON *chain = chain_from_picked(map, picked, is_model_of_full_id);
    if (chain == NULL || chain->child != NULL) {
        return chain;
    }
    cJSON_Delete(chain);
    return chain_from_picked(map, picked, is_model_named);
}

static int is_meant(const routing_resolver *resolver, size_t offer, const char *picked) {
    return model_id_means(picked, &resolver->offers[offer]);
}

/** How many offered models the picked id means, `*last` one of them. */
static size_t count_meant(const routing_resolver *resolver, const char *picked, size_t *last) {
    size_t count = 0;
    for (size_t index = 0; index < resolver->offer_count; index++) {
        if (is_meant(resolver, index, picked)) {
            *last = index;
            count++;
        }
    }
    return count;
}

static cJSON *listed_id(const routing_resolver *resolver, size_t offer) {
    const forebay_model_source *source = &resolver->offers[offer];
    if (!model_id_needs_full(resolver->offers, resolver->offer_count, offer)) {
        return cJSON_CreateString(source->model);
    }
    char *full = routing_formatted("%s:%s", source->provider, source->model);
    cJSON *id = full == NULL ? NULL : cJSON_CreateString(full);
    spisor_memory_release(full);
    return id;
}

/** The listed ids of every offered model the picked id means; NULL when memory runs out. */
static cJSON *listed_ids(const routing_resolver *resolver, const char *picked) {
    cJSON *ids = cJSON_CreateArray();
    for (size_t index = 0; ids != NULL && index < resolver->offer_count; index++) {
        if (is_meant(resolver, index, picked) && !service_push(ids, listed_id(resolver, index))) {
            cJSON_Delete(ids);
            return NULL;
        }
    }
    return ids;
}

/** Has the one offered model the picked id means answer it, and none where it means two. */
static int resolve_offered(const routing_resolver *resolver, const char *picked, resolution *resolved) {
    size_t offer = 0;
    size_t count = count_meant(resolver, picked, &offer);
    if (count > 1) {
        resolved->either = listed_ids(resolver, picked);
        return resolved->either != NULL;
    }
    if (count == 1) {
        cJSON_Delete(resolved->owned_chain);
        resolved->owned_chain = single_chain(cJSON_GetArrayItem(resolver->catalog, (int)offer));
        resolved->is_offered = 1;
    }
    return resolved->owned_chain != NULL;
}

/** @implNote No slot stands in for a picked model that is gone, so its chain is empty then. */
static int resolve_picked(const routing_resolver *resolver, const char *picked, resolution *resolved) {
    resolved->is_picked = 1;
    resolved->owned_chain = chosen_chain(resolver->map, picked);
    int is_resolved = resolved->owned_chain != NULL &&
                      (resolved->owned_chain->child != NULL || resolve_offered(resolver, picked, resolved));
    resolved->chain = resolved->owned_chain;
    return is_resolved;
}

/**
 * A picked model answers itself; any other name goes to the closest slot whose name it holds, when that is filled, else to the
 * default.
 */
static int resolve_chain(const routing_resolver *resolver, const char *requested, resolution *resolved) {
    const cJSON *map = resolver->map;
    *resolved = (resolution){NULL, NULL, 0, 0, 0, NULL};
    if (is_picked(resolver, requested)) {
        return resolve_picked(resolver, requested, resolved);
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
        (resolved->either != NULL && !service_add(result, "either", cJSON_Duplicate(resolved->either, 1))) ||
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

/** Notes whose model each entry of the resolver's catalog is; 0 when memory runs out. */
static int note_offers(routing_resolver *resolver) {
    const cJSON *entry = NULL;
    resolver->offers = spisor_memory_allocate_zeroed((size_t)cJSON_GetArraySize(resolver->catalog) + 1, sizeof *resolver->offers);
    if (resolver->offers == NULL) {
        return 0;
    }
    cJSON_ArrayForEach(entry, resolver->catalog) {
        resolver->offers[resolver->offer_count++] = source_of(entry);
    }
    return 1;
}

int routing_open_resolver(const routing_profile *profile, const cJSON *map, const cJSON *models,
                          routing_resolver *resolver, routing_refusal *refusal) {
    *resolver = (routing_resolver){0};
    resolver->tier_order = profile->tier_order;
    resolver->tier_fallback = profile->tier_fallback;
    routing_pattern *unserved = NULL;
    if (compile_native_pattern(profile, &resolver->native, refusal) &&
        routing_compile_unserved_pattern(profile, &unserved, refusal)) {
        resolver->map = normalized_map(map);
        resolver->catalog = routing_catalog(models, unserved);
    }
    routing_pattern_free(unserved);
    if (resolver->map == NULL || resolver->catalog == NULL || !note_offers(resolver)) {
        routing_close_resolver(resolver);
        return 0;
    }
    return 1;
}

void routing_close_resolver(routing_resolver *resolver) {
    cJSON_Delete(resolver->map);
    cJSON_Delete(resolver->catalog);
    spisor_memory_release(resolver->offers);
    routing_pattern_free(resolver->native);
    *resolver = (routing_resolver){0};
}

cJSON *routing_resolved_by(const routing_resolver *resolver, const char *requested) {
    int is_native = resolver->native == NULL || matches_native(resolver->native, requested);
    resolution resolved;
    cJSON *result = resolve_chain(resolver, requested, &resolved) ? answer_for(&resolved, is_native) : NULL;
    cJSON_Delete(resolved.owned_chain);
    cJSON_Delete(resolved.either);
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

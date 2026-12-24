#include "routing_model_map.h"

#include <stdio.h>
#include <string.h>

#include "spisor/model_map.h"

#include "ascii_case.h"
#include "routing_tiers.h"

static const char *text_of(const cJSON *entry, const char *member) {
    return cJSON_GetObjectItemCaseSensitive(entry, member)->valuestring;
}

static const cJSON *find_entry(const cJSON *catalog, const char *provider, const char *model) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, catalog) {
        if (strcmp(text_of(entry, "provider"), provider) == 0 && strcmp(text_of(entry, "model"), model) == 0) {
            return entry;
        }
    }
    return NULL;
}

static int provider_known(const cJSON *catalog, const char *provider) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, catalog) {
        if (strcmp(text_of(entry, "provider"), provider) == 0) {
            return 1;
        }
    }
    return 0;
}

/** The first catalog entry of the provider (any provider when NULL) whose id holds the keyword. */
static const cJSON *derive_in(const cJSON *catalog, const char *provider, const char *keyword) {
    if (keyword == NULL || keyword[0] == '\0') {
        return NULL;
    }
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, catalog) {
        if ((provider == NULL || strcmp(text_of(entry, "provider"), provider) == 0) &&
            service_contains_ignoring_case(text_of(entry, "model"), keyword)) {
            return entry;
        }
    }
    return NULL;
}

static cJSON *assignment_from_entry(const cJSON *entry, int derived) {
    return routing_assignment(text_of(entry, "provider"), text_of(entry, "model"), text_of(entry, "name"), derived);
}

static int keep_stored(cJSON *kept, const cJSON *catalog, const cJSON *stored_entry) {
    if (routing_is_own_login(stored_entry)) {
        return service_push(kept, routing_own_login(0));
    }
    const char *provider = text_of(stored_entry, "provider");
    const char *model = text_of(stored_entry, "model");
    const cJSON *found = find_entry(catalog, provider, model);
    if (found != NULL) {
        return service_push(kept, assignment_from_entry(found, 0));
    }
    if (!provider_known(catalog, provider)) {
        return service_push(kept, routing_assignment(provider, model, model, 0));
    }
    return 1;
}

static int derive_into(cJSON *chain, const cJSON *entry) {
    return entry == NULL || service_push(chain, assignment_from_entry(entry, 1));
}

static int derive_unset(cJSON *chain, const cJSON *catalog, const routing_profile *profile, const char *keyword) {
    const cJSON *entry = derive_in(catalog, profile->tier_source_provider, keyword);
    if (entry == NULL) {
        entry = derive_in(catalog, NULL, keyword);
    }
    return derive_into(chain, entry);
}

/** The slot of the object named as `name` whatever its case, or NULL. */
static const cJSON *slot_named(const cJSON *map, const char *name) {
    const cJSON *slot = NULL;
    cJSON_ArrayForEach(slot, map) {
        if (ascii_equals_ignoring_case(slot->string, name)) {
            return slot;
        }
    }
    return NULL;
}

static int keep_every_stored(cJSON *kept, const cJSON *stored_chain) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, stored_chain) {
        if (!service_push(kept, routing_assignment(text_of(entry, "provider"), text_of(entry, "model"),
                                                   text_of(entry, "model"), 0))) {
            return 0;
        }
    }
    return 1;
}

/**
 * Heals a fully stale chain inside the provider it named, else leaves it as it was stored.
 *
 * @implNote Never inside a name two plugins go by, as the prompts of one would then go to the other.
 */
static int heal_or_keep(cJSON *picked, const cJSON *catalog, const cJSON *stored_chain, const routing_profile *profile,
                        const char *keyword) {
    const char *provider = text_of(stored_chain->child, "provider");
    const cJSON *healed = routing_is_listed(profile->contested, provider) ? NULL : derive_in(catalog, provider, keyword);
    return healed != NULL ? derive_into(picked, healed) : keep_every_stored(picked, stored_chain);
}

/**
 * A stored entry is kept while the catalog holds its model; a fully stale chain heals only inside the provider it
 * named, and only a slot with nothing stored derives from the whole catalog.
 *
 * @implNote A stale chain that cannot heal stays, so its models are answered by the provider the user chose, if with
 * an error, and never by the default of another.
 */
static cJSON *pick(const cJSON *catalog, const cJSON *stored_map, const routing_profile *profile, const char *slot,
                   const char *keyword) {
    cJSON *stored_chain = routing_normalize_chain(slot_named(stored_map, slot));
    cJSON *picked = cJSON_CreateArray();
    int ok = stored_chain != NULL && picked != NULL;
    const cJSON *stored_entry = NULL;
    cJSON_ArrayForEach(stored_entry, stored_chain) {
        ok = ok && keep_stored(picked, catalog, stored_entry);
    }
    if (ok && cJSON_GetArraySize(picked) == 0) {
        ok = cJSON_GetArraySize(stored_chain) > 0 ? heal_or_keep(picked, catalog, stored_chain, profile, keyword)
                                                  : derive_unset(picked, catalog, profile, keyword);
    }
    cJSON_Delete(stored_chain);
    if (!ok) {
        cJSON_Delete(picked);
        return NULL;
    }
    return picked;
}

static int set_slot(cJSON *map, const char *slot, cJSON *chain) {
    if (chain == NULL) {
        return 0;
    }
    if (cJSON_GetObjectItemCaseSensitive(map, slot) == NULL) {
        return service_add(map, slot, chain);
    }
    if (!cJSON_ReplaceItemInObjectCaseSensitive(map, slot, chain)) {
        cJSON_Delete(chain);
        return 0;
    }
    return 1;
}

/** Whether the user put the application's own login first in the slot, whatever the catalog left of its chain. */
static int is_own_login_first(const cJSON *stored_map, const char *slot) {
    const cJSON *stored = slot_named(stored_map, slot);
    return routing_is_own_login(cJSON_IsArray(stored) ? stored->child : stored);
}

static cJSON *derived_assignment(const cJSON *entry) {
    return routing_is_own_login(entry)
               ? routing_own_login(1)
               : routing_assignment(text_of(entry, "provider"), text_of(entry, "model"), text_of(entry, "name"), 1);
}

/** The chain as no one's choice, with the application's own login only when `takes_own_login`. */
static cJSON *derived_copy(const cJSON *chain, int takes_own_login) {
    cJSON *copy = cJSON_CreateArray();
    if (copy == NULL) {
        return NULL;
    }
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        if ((takes_own_login || !routing_is_own_login(entry)) && !service_push(copy, derived_assignment(entry))) {
            cJSON_Delete(copy);
            return NULL;
        }
    }
    return copy;
}

/** What answers a model nobody mapped: a copy of the first slot that has something for it, empty for none. */
static cJSON *copy_of_first(const cJSON *map, const cJSON *stored_map) {
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        cJSON *copy = derived_copy(chain, is_own_login_first(stored_map, chain->string));
        if (copy == NULL || cJSON_GetArraySize(copy) > 0) {
            return copy;
        }
        cJSON_Delete(copy);
    }
    return cJSON_CreateArray();
}

static cJSON *default_chain(const cJSON *map, const cJSON *catalog, const cJSON *stored_map,
                            const routing_profile *profile) {
    cJSON *own = pick(catalog, stored_map, profile, ROUTING_DEFAULT_SLOT, NULL);
    if (own == NULL || cJSON_GetArraySize(own) > 0) {
        return own;
    }
    cJSON_Delete(own);
    return copy_of_first(map, stored_map);
}

/** Adds every stored slot no tier names, since the user mapped it; 0 when memory runs out. */
static int add_untiered_slots(cJSON *map, const cJSON *catalog, const cJSON *stored_map,
                              const routing_profile *profile) {
    const cJSON *stored = NULL;
    cJSON_ArrayForEach(stored, stored_map) {
        const char *name = stored->string;
        if (slot_named(map, name) == NULL && !ascii_equals_ignoring_case(name, ROUTING_DEFAULT_SLOT) &&
            !set_slot(map, name, pick(catalog, stored_map, profile, name, name))) {
            return 0;
        }
    }
    return 1;
}

static cJSON *resolve_map(const cJSON *tiers, const cJSON *catalog, const cJSON *stored_map,
                          const routing_profile *profile) {
    cJSON *map = cJSON_CreateObject();
    int ok = map != NULL;
    const cJSON *tier = NULL;
    cJSON_ArrayForEach(tier, tiers) {
        ok = ok && set_slot(map, tier->valuestring,
                            pick(catalog, stored_map, profile, tier->valuestring, tier->valuestring));
    }
    ok = ok && add_untiered_slots(map, catalog, stored_map, profile);
    ok = ok && set_slot(map, ROUTING_DEFAULT_SLOT, default_chain(map, catalog, stored_map, profile));
    if (!ok) {
        cJSON_Delete(map);
        return NULL;
    }
    return map;
}

/** Slots whose primary is derived, which is what the router announces as a healed mapping. */
static cJSON *healed_slots(const cJSON *map) {
    cJSON *healed = cJSON_CreateArray();
    if (healed == NULL) {
        return NULL;
    }
    const cJSON *chain = NULL;
    cJSON_ArrayForEach(chain, map) {
        const cJSON *primary = chain->child;
        if (primary != NULL && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(primary, "derived")) &&
            !service_push(healed, cJSON_CreateString(chain->string))) {
            cJSON_Delete(healed);
            return NULL;
        }
    }
    return healed;
}

static cJSON *answer_for(const cJSON *tiers, const cJSON *catalog, const cJSON *stored_map,
                         const routing_profile *profile) {
    cJSON *map = resolve_map(tiers, catalog, stored_map, profile);
    cJSON *healed = map == NULL ? NULL : healed_slots(map);
    cJSON *result = healed == NULL ? NULL : cJSON_CreateObject();
    if (result == NULL) {
        cJSON_Delete(map);
        cJSON_Delete(healed);
        return NULL;
    }
    if (!service_add(result, "map", map)) {
        cJSON_Delete(healed);
        cJSON_Delete(result);
        return NULL;
    }
    if (!service_add(result, "healed", healed)) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

/** The plugin's stored map, `settings.routing.modelMap`, or the empty map when any step of that path is absent. */
static const cJSON *stored_map_of(const cJSON *settings, const cJSON *empty) {
    const cJSON *routing = cJSON_GetObjectItemCaseSensitive(settings, "routing");
    const cJSON *declared = cJSON_GetObjectItemCaseSensitive(routing, "modelMap");
    return declared == NULL ? empty : declared;
}

static int is_named_twice(const cJSON *stored, const cJSON *slot) {
    return slot_named(stored, slot->string) != slot;
}

static int is_space_or_control(char letter) {
    return (unsigned char)letter <= ' ';
}

static int has_edge_space(const char *name) {
    size_t length = strlen(name);
    return length > 0 && (is_space_or_control(name[0]) || is_space_or_control(name[length - 1]));
}

/** What is wrong with the name of a stored slot, or NULL for one an id can be matched to. */
static const char *name_fault(const cJSON *stored, const cJSON *slot) {
    if (slot->string[0] == '\0') {
        return "with no name";
    }
    if (has_edge_space(slot->string)) {
        return "with a space at an end of its name";
    }
    if (routing_is_reserved_slot(slot->string)) {
        return "under a name routing keeps for itself";
    }
    return is_named_twice(stored, slot) ? "twice, whatever the case of its letters" : NULL;
}

static spisor_status refuse_map(const char *cause, service_reply *reply) {
    return service_refuse(cause, "store routing.modelMap as an object of tiers to lists of {provider, model, name} or {ownLogin: true}",
                          reply);
}

/** Whether a slot's name was refused, the first at fault named. */
static int refuses_slot_names(const cJSON *stored, service_reply *reply, spisor_status *status) {
    char cause[320];
    const cJSON *slot = NULL;
    cJSON_ArrayForEach(slot, stored) {
        const char *fault = name_fault(stored, slot);
        if (fault != NULL) {
            snprintf(cause, sizeof cause, "the stored model map routing.modelMap holds the slot \"%.200s\" %s",
                     slot->string, fault);
            *status = refuse_map(cause, reply);
            return 1;
        }
    }
    return 0;
}

/**
 * Refuses a stored map of any shape but spisor/model_map.h's, or a slot no id can be matched to, naming the slot at
 * fault; 0 when it is one.
 *
 * @implNote A map of another shape is refused rather than reshaped, so it is repaired where it is stored and every
 * reader of it, the front door's launch included, reads the one shape.
 */
static int refuses_stored_map(const cJSON *stored, service_reply *reply, spisor_status *status) {
    const char *fault = spisor_model_map_fault(stored);
    char cause[320];
    if (fault == NULL) {
        return refuses_slot_names(stored, reply, status);
    }
    if (!cJSON_IsObject(stored)) {
        snprintf(cause, sizeof cause, "the stored model map routing.modelMap is no object of tiers to lists of models");
    } else {
        snprintf(cause, sizeof cause, "the stored model map routing.modelMap holds %.200s as no list of {provider, model, name} "
                                       "or {ownLogin: true}",
                 fault);
    }
    *status = refuse_map(cause, reply);
    return 1;
}

static spisor_status answer_call(const cJSON *profile_json, const cJSON *settings, const cJSON *models,
                                 const cJSON *contested, service_reply *reply) {
    spisor_status status = SPISOR_OK;
    routing_profile profile;
    if (!routing_read_profile(profile_json, NEEDS_TIERS | NEEDS_UNSERVED_PATTERN, &profile, reply, &status)) {
        return status;
    }
    profile.contested = contested;
    routing_refusal refusal = {0, "", NULL};
    cJSON *tiers = routing_detect_tiers(&profile, models, &refusal);
    if (tiers == NULL) {
        return routing_answer_refusal(&refusal, reply);
    }
    routing_pattern *unserved = NULL;
    if (!routing_compile_unserved_pattern(&profile, &unserved, &refusal)) {
        cJSON_Delete(tiers);
        return refusal.refused ? routing_answer_refusal(&refusal, reply)
                               : service_answer(NULL, reply);
    }
    cJSON *empty = cJSON_CreateObject();
    const cJSON *stored = empty == NULL ? NULL : stored_map_of(settings, empty);
    if (stored != NULL && refuses_stored_map(stored, reply, &status)) {
        cJSON_Delete(empty);
        cJSON_Delete(tiers);
        routing_pattern_free(unserved);
        return status;
    }
    cJSON *catalog = routing_catalog(models, unserved);
    cJSON *result = (catalog == NULL || empty == NULL) ? NULL : answer_for(tiers, catalog, stored, &profile);
    status = service_answer(result, reply);
    cJSON_Delete(tiers);
    cJSON_Delete(catalog);
    cJSON_Delete(empty);
    routing_pattern_free(unserved);
    return status;
}

spisor_status routing_model_map_call(const cJSON *argument, service_reply *reply) {
    return answer_call(cJSON_GetObjectItemCaseSensitive(argument, "profile"),
                       cJSON_GetObjectItemCaseSensitive(argument, "settings"),
                       cJSON_GetObjectItemCaseSensitive(argument, "models"),
                       cJSON_GetObjectItemCaseSensitive(argument, "contested"), reply);
}

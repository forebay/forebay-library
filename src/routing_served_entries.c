#include "routing_served_entries.h"

#include <string.h>

#include "answer_storage.h"
#include "routing_arguments.h"
#include "routing_catalog_state.h"
#include "routing_model_takes.h"
#include "routing_resolve.h"

static const forebay_catalog_model *model_among(const forebay_catalog_provider *provider, const char *id) {
    for (size_t index = 0; index < provider->model_count; index++) {
        if (strcmp(provider->models[index].id, id) == 0) {
            return &provider->models[index];
        }
    }
    return NULL;
}

/** What a target's provider says of it: its model, NULL for none, and whether the provider is there without offering it. */
typedef struct target_state {
    const forebay_catalog_model *stated;
    int is_withdrawn;
} target_state;

/** @implNote Two plugins may answer one provider name, so each of that name is looked through. */
static target_state offered_state(const forebay_catalog_read_answer *answer, const char *provider, const char *id) {
    target_state state = {NULL, 0};
    for (size_t index = 0; index < answer->provider_count && state.stated == NULL; index++) {
        if (strcmp(answer->providers[index].provider, provider) == 0) {
            state.stated = model_among(&answer->providers[index], id);
            state.is_withdrawn = state.stated == NULL;
        }
    }
    return state;
}

/** The target as its provider stated it last, one that left included. */
static target_state state_of(const forebay_catalog *catalog, const forebay_catalog_read_answer *answer, const cJSON *target) {
    const char *provider = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(target, "provider"));
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(target, "model"));
    target_state state = offered_state(answer, provider, id);
    const catalog_kept *gone = catalog->gone;
    for (; !state.is_withdrawn && state.stated == NULL && gone != NULL; gone = gone->next) {
        if (strcmp(gone->provider.provider, provider) == 0) {
            state.stated = model_among(&gone->provider, id);
        }
    }
    return state;
}

/** Takes a target's limit, or `assumed` for one it does not state, where it is smaller; 0 is unknown and never smaller. */
static void take_smaller(uint64_t *smallest, uint64_t stated, uint64_t assumed) {
    uint64_t limit = stated != 0 ? stated : assumed;
    if (limit != 0 && (*smallest == 0 || limit < *smallest)) {
        *smallest = limit;
    }
}

static void set_limit(uint32_t *is_present, uint64_t *limit, uint64_t smallest) {
    if (smallest != 0) {
        *is_present = 1;
        *limit = smallest;
    }
}

/**
 * @implNote The application's own login is passed over: an application that reads these limits cannot use it. So is a model its
 * provider no longer offers, which is asked for nothing.
 */
static int take_chain_limits(const forebay_catalog *catalog, const forebay_catalog_read_answer *answer,
                             const cJSON *chain, void **storage, forebay_catalog_model *entry) {
    uint64_t context = 0;
    uint64_t output = 0;
    int is_first = 1;
    const cJSON *target = NULL;
    cJSON_ArrayForEach(target, chain) {
        if (routing_is_own_login(target)) {
            continue;
        }
        const target_state state = state_of(catalog, answer, target);
        const forebay_catalog_model *stated = state.stated;
        if (state.is_withdrawn) {
            continue;
        }
        take_smaller(&context, stated != NULL && stated->has_context ? stated->context : 0,
                     catalog->defaults.default_context);
        take_smaller(&output, stated != NULL && stated->has_output ? stated->output : 0, catalog->defaults.default_output);
        if (!is_first) {
            routing_narrow_takes(entry, stated);
        } else if (stated != NULL && !routing_copy_takes(storage, stated, entry)) {
            return 0;
        } else if (stated == NULL) {
            entry->has_takes = 0;
        }
        is_first = 0;
    }
    set_limit(&entry->has_context, &entry->context, context);
    set_limit(&entry->has_output, &entry->output, output);
    return 1;
}

static int take_served_limits(const forebay_catalog *catalog, forebay_catalog_read_answer *answer,
                              const routing_resolver *resolver, forebay_catalog_model *entries) {
    for (size_t index = 0; index < answer->entry_count; index++) {
        cJSON *resolution = routing_resolved_by(resolver, entries[index].id);
        if (resolution == NULL) {
            return 0;
        }
        int is_taken = take_chain_limits(catalog, answer, cJSON_GetObjectItemCaseSensitive(resolution, "chain"),
                                         &answer->storage, &entries[index]);
        cJSON_Delete(resolution);
        if (!is_taken) {
            return 0;
        }
    }
    return 1;
}

/**
 * Opens a resolver over the catalog's own profile and map and over `models`, which outlive it; 0 with `is_refused` telling a
 * refused profile from memory.
 */
static int open_resolver(const forebay_catalog *catalog, const cJSON *models, routing_resolver *resolver, int *is_refused) {
    spisor_refusal unread = SPISOR_INIT(spisor_refusal);
    service_reply reply = {SPISOR_OK, NULL, &unread};
    spisor_status status = SPISOR_OK;
    routing_refusal refusal = {0, "", NULL};
    routing_profile profile;
    int is_open = models != NULL &&
                  routing_read_profile(catalog->profile, ROUTING_RESOLUTION_NEEDS, &profile, &reply, &status) &&
                  routing_open_resolver(&profile, catalog->map, models, NULL, resolver, &refusal);
    *is_refused = refusal.refused || status == SPISOR_REFUSED || status == SPISOR_MALFORMED;
    spisor_refusal_release(&unread);
    return is_open;
}

/** @implNote A profile that is refused leaves the limits as they are listed: the step it refuses too says why. */
int routing_fill_served_entries(const forebay_catalog *catalog, forebay_catalog_read_answer *answer) {
    forebay_catalog_model *served = forebay_storage_array(&answer->storage, answer->entry_count, sizeof *served);
    routing_resolver resolver;
    int is_refused = 0;
    if (answer->entry_count > 0 && served == NULL) {
        return 0;
    }
    if (answer->entry_count > 0) {
        memcpy(served, answer->entries, answer->entry_count * sizeof *served);
    }
    answer->served_entries = served;
    answer->served_entry_count = answer->entry_count;
    if (catalog->map == NULL || answer->entry_count == 0) {
        return 1;
    }
    cJSON *models = routing_catalog_json(answer->providers, answer->provider_count);
    int is_open = open_resolver(catalog, models, &resolver, &is_refused);
    int is_taken = is_open ? take_served_limits(catalog, answer, &resolver, served) : is_refused;
    if (is_open) {
        routing_close_resolver(&resolver);
    }
    cJSON_Delete(models);
    return is_taken;
}

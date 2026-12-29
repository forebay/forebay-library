#include "routing_full_id.h"

#include <string.h>

#include "model_id.h"
#include "routing_plan.h"
#include "routing_support.h"
#include "spisor/allocation.h"

static const char *provider_of(const cJSON *entry) {
    const char *provider = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "provider"));
    return provider == NULL ? "" : provider;
}

int routing_full_ids_open(routing_full_ids *ids, const cJSON *models, const cJSON *map, const cJSON *plan) {
    const cJSON *gone = cJSON_GetObjectItemCaseSensitive(map, ROUTING_GONE_SLOT);
    const cJSON *entry = NULL;
    size_t most = (size_t)cJSON_GetArraySize(models) + (size_t)cJSON_GetArraySize(gone);
    int is_unanswered = cJSON_GetObjectItemCaseSensitive(map, ROUTING_UNANSWERED_SLOT) != NULL;
    int saw_any = most > 0 || gone != NULL || is_unanswered;
    *ids = (routing_full_ids){NULL, 0, map, plan, is_unanswered || routing_plan_awaits(plan, saw_any)};
    ids->known = spisor_memory_allocate_zeroed(most + 1, sizeof *ids->known);
    if (ids->known == NULL) {
        return 0;
    }
    cJSON_ArrayForEach(entry, models) {
        ids->known[ids->count++] = entry->string;
    }
    cJSON_ArrayForEach(entry, gone) {
        ids->known[ids->count++] = provider_of(entry);
    }
    return 1;
}

void routing_full_ids_close(routing_full_ids *ids) {
    spisor_memory_release((void *)ids->known);
    *ids = (routing_full_ids){0};
}

int routing_full_ids_reads(const routing_full_ids *ids, const char *id) {
    return model_id_names_one_of(id, ids->known, ids->count);
}

static int is_in_a_slot(const cJSON *map, const char *id) {
    const cJSON *chain = NULL;
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(chain, map) {
        cJSON_ArrayForEach(entry, chain) {
            if (model_id_names(id, provider_of(entry))) {
                return 1;
            }
        }
    }
    return 0;
}

int routing_full_ids_may_read(const routing_full_ids *ids, const char *id) {
    return model_id_names_any(id) && (ids->is_one_unnamed || routing_full_ids_reads(ids, id) || is_in_a_slot(ids->map, id) ||
                                      routing_plan_named_by(ids->plan, id) != NULL);
}

int routing_full_ids_needs_plan(const routing_full_ids *ids, const char *id) {
    return ids->plan == NULL && model_id_names_any(id) && !routing_full_ids_may_read(ids, id);
}

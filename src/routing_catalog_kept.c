#include <string.h>

#include "answer_storage.h"
#include "routing_arguments.h"
#include "routing_catalog_state.h"
#include "routing_model_map.h"
#include "spisor/allocation.h"

static int copy_model(void **storage, const forebay_catalog_model *from, forebay_catalog_model *to) {
    *to = *from;
    return forebay_storage_text(storage, from->id, &to->id) && forebay_storage_text(storage, from->name, &to->name);
}

int routing_catalog_copy_provider(void **storage, const forebay_catalog_provider *from, forebay_catalog_provider *to) {
    forebay_catalog_model *models = forebay_storage_array(storage, from->model_count, sizeof *models);
    const char **ranking = forebay_storage_array(storage, from->ranking_count, sizeof *ranking);
    if ((from->model_count > 0 && models == NULL) || (from->ranking_count > 0 && ranking == NULL)) {
        return 0;
    }
    *to = *from;
    to->models = models;
    to->ranking = ranking;
    for (size_t index = 0; index < from->model_count; index++) {
        if (!copy_model(storage, &from->models[index], &models[index])) {
            return 0;
        }
    }
    for (size_t index = 0; index < from->ranking_count; index++) {
        if (!forebay_storage_text(storage, from->ranking[index], &ranking[index])) {
            return 0;
        }
    }
    return forebay_storage_text(storage, from->provider, &to->provider) &&
           forebay_storage_text(storage, from->default_model, &to->default_model);
}

/** @implNote Longer than any ask that still comes to an end, so a provider that lost one is asked again. */
#define ASK_LOST_AFTER_MILLISECONDS 60000

/** The ask of `implementation` as a round `id` starts at `now` after `previous`: the one still out, or a new one. */
static catalog_ask ask_of(const catalog_round *previous, const char *implementation, uint64_t id, double now) {
    catalog_ask fresh = {now, id, now, 1, 0, 0};
    for (size_t index = 0; previous != NULL && index < previous->count; index++) {
        const catalog_ask *before = &previous->asks[index];
        if (strcmp(previous->implementations[index], implementation) != 0) {
            continue;
        }
        fresh.since = before->since;
        fresh.answered = before->answered;
        if (before->is_out && now - before->asked < ASK_LOST_AFTER_MILLISECONDS) {
            fresh.round = before->round;
            fresh.asked = before->asked;
        }
    }
    return fresh;
}

catalog_round *routing_catalog_new_round(const catalog_round *previous, const forebay_catalog_event_argument *event) {
    size_t count = event->implementation_count;
    void *storage = NULL;
    catalog_round *round = forebay_storage_allocate(&storage, sizeof *round);
    const char **names = forebay_storage_array(&storage, count, sizeof *names);
    catalog_ask *asks = forebay_storage_array(&storage, count, sizeof *asks);
    if (round == NULL || (count > 0 && (names == NULL || asks == NULL))) {
        forebay_storage_release(storage);
        return NULL;
    }
    round->id = previous == NULL ? 1 : previous->id + 1;
    for (size_t index = 0; index < count; index++) {
        if (!forebay_storage_text(&storage, event->implementations[index], &names[index])) {
            forebay_storage_release(storage);
            return NULL;
        }
        asks[index] = ask_of(previous, names[index], round->id, event->now);
    }
    round->started = event->now;
    round->implementations = names;
    round->asks = asks;
    round->count = count;
    round->storage = storage;
    return round;
}

void routing_catalog_free_round(catalog_round *round) {
    if (round != NULL) {
        forebay_storage_release(round->storage);
    }
}

catalog_kept *routing_catalog_new_kept(const char *implementation, const forebay_catalog_provider *provider) {
    void *storage = NULL;
    catalog_kept *kept = forebay_storage_allocate(&storage, sizeof *kept);
    if (kept == NULL || !forebay_storage_text(&storage, implementation, &kept->implementation) ||
        !routing_catalog_copy_provider(&storage, provider, &kept->provider)) {
        forebay_storage_release(storage);
        return NULL;
    }
    kept->storage = storage;
    return kept;
}

void routing_catalog_free_kept(catalog_kept *kept) {
    if (kept != NULL) {
        forebay_storage_release(kept->storage);
    }
}

void routing_catalog_free_list(catalog_kept *first) {
    while (first != NULL) {
        catalog_kept *next = first->next;
        routing_catalog_free_kept(first);
        first = next;
    }
}

const catalog_kept *routing_catalog_kept_of(const forebay_catalog *catalog, const catalog_kept *fresh,
                                            const char *implementation) {
    if (fresh != NULL && strcmp(fresh->implementation, implementation) == 0) {
        return fresh;
    }
    for (const catalog_kept *kept = catalog->kept; kept != NULL; kept = kept->next) {
        if (strcmp(kept->implementation, implementation) == 0) {
            return kept;
        }
    }
    return NULL;
}

/** The providers `round` reads, in its order, borrowed from the kept answers; NULL when memory runs out. */
static forebay_catalog_provider *providers_of(const forebay_catalog *catalog, const catalog_round *round,
                                              const catalog_kept *fresh, size_t *count) {
    forebay_catalog_provider *providers = spisor_memory_allocate_zeroed(round->count + 1, sizeof *providers);
    *count = 0;
    for (size_t index = 0; providers != NULL && index < round->count; index++) {
        const catalog_kept *kept = routing_catalog_kept_of(catalog, fresh, round->implementations[index]);
        if (kept != NULL) {
            providers[(*count)++] = kept->provider;
        }
    }
    return providers;
}

static cJSON *derivation_call(const forebay_catalog *catalog, const cJSON *settings, const cJSON *contested,
                              const forebay_catalog_provider *providers, size_t count) {
    cJSON *call = cJSON_CreateObject();
    if (call == NULL || !routing_add_json(call, "profile", cJSON_CreateObjectReference(catalog->profile->child)) ||
        (contested != NULL && !routing_add_json(call, "contested", cJSON_CreateArrayReference(contested->child))) ||
        !routing_add_json(call, "settings", cJSON_CreateObjectReference(settings->child)) ||
        !routing_add_json(call, "models", routing_catalog_json(providers, count))) {
        cJSON_Delete(call);
        return NULL;
    }
    return call;
}

static const char PASSED_OVER_WARNING[] = "the changed model map could not be derived, so the one before it stays: ";
static const char CONTESTED_WARNING[] = "two plugins go by one provider name, so each is asked only for what it alone offers: ";
static const char UNREADABLE_WARNING[] = "the model map could not be derived, so every model is refused: ";

int routing_catalog_warn(cJSON *log, const char *prefix, const char *text) {
    size_t prefix_length = strlen(prefix);
    size_t text_length = strlen(text);
    char *message = spisor_memory_allocate(prefix_length + text_length + 1);
    cJSON *line = cJSON_CreateObject();
    int added = message != NULL && line != NULL;
    if (added) {
        memcpy(message, prefix, prefix_length);
        memcpy(message + prefix_length, text, text_length + 1);
        added = cJSON_AddStringToObject(line, "level", "warn") != NULL &&
                cJSON_AddStringToObject(line, "message", message) != NULL && cJSON_AddItemToArray(log, line);
    }
    spisor_memory_release(message);
    if (!added) {
        cJSON_Delete(line);
    }
    return added;
}

/** Whether another implementation still offered answered this one's name. */
static int is_named_by_another(const forebay_catalog *catalog, const catalog_kept *fresh) {
    for (const catalog_kept *kept = catalog->kept; kept != NULL; kept = kept->next) {
        if (strcmp(kept->implementation, fresh->implementation) != 0 &&
            strcmp(kept->provider.provider, fresh->provider.provider) == 0) {
            return 1;
        }
    }
    return 0;
}

int routing_catalog_note_contested(const forebay_catalog *catalog, catalog_prepared *prepared, cJSON *log) {
    const char *name = prepared->kept->provider.provider;
    if (!is_named_by_another(catalog, prepared->kept) || routing_is_listed(catalog->contested, name)) {
        return 1;
    }
    prepared->contested = catalog->contested == NULL ? cJSON_CreateArray() : cJSON_Duplicate(catalog->contested, 1);
    return prepared->contested != NULL && service_push(prepared->contested, cJSON_CreateString(name)) &&
           routing_catalog_warn(log, CONTESTED_WARNING, name);
}

/** @implNote Every derivation of a catalog is refused alike, so only the first is told of. */
static spisor_status take_refusal(const forebay_catalog *catalog, const service_reply *reply,
                                  catalog_prepared *prepared, cJSON *log) {
    const char *detail = reply->refusal->detail == NULL ? "" : reply->refusal->detail;
    prepared->unreadable = cJSON_CreateString(detail);
    int is_told = catalog->unreadable != NULL || routing_catalog_warn(log, UNREADABLE_WARNING, detail);
    return prepared->unreadable != NULL && is_told ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status take_derived(const forebay_catalog *catalog, const service_reply *reply, spisor_status status,
                                  catalog_prepared *prepared, cJSON *log) {
    if (status == SPISOR_OK) {
        prepared->map = cJSON_DetachItemFromObjectCaseSensitive(reply->result, "map");
        return prepared->map == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    return status == SPISOR_REFUSED || status == SPISOR_MALFORMED ? take_refusal(catalog, reply, prepared, log)
                                                                  : SPISOR_OUT_OF_MEMORY;
}

/** Whether settings that gave no map leave an earlier one to go by. */
static int passes_over(const forebay_catalog *catalog, const catalog_prepared *prepared, spisor_status status) {
    return prepared->settings != NULL && catalog->map != NULL && (status == SPISOR_REFUSED || status == SPISOR_MALFORMED);
}

/** Puts the prepared settings aside with a warning; OUT_OF_MEMORY when that runs out. */
static spisor_status pass_over(const service_reply *reply, catalog_prepared *prepared, cJSON *log) {
    const char *detail = reply->refusal->detail == NULL ? "" : reply->refusal->detail;
    prepared->declined = prepared->settings;
    prepared->settings = NULL;
    cJSON_Delete(prepared->doubt);
    char *doubt = routing_formatted("%s, so choose the models again", detail);
    prepared->doubt = doubt == NULL ? NULL : cJSON_CreateString(doubt);
    spisor_memory_release(doubt);
    return prepared->doubt != NULL && routing_catalog_warn(log, PASSED_OVER_WARNING, detail)
               ? SPISOR_OK
               : SPISOR_OUT_OF_MEMORY;
}

/** Derives the map from the prepared settings, else from those the catalog has. */
static spisor_status derive_once(const forebay_catalog *catalog, const catalog_round *round, catalog_prepared *prepared,
                                 cJSON *log) {
    size_t count = 0;
    const cJSON *settings = prepared->settings != NULL ? prepared->settings : catalog->settings;
    const cJSON *contested = prepared->contested != NULL ? prepared->contested : catalog->contested;
    forebay_catalog_provider *providers = providers_of(catalog, round, prepared->kept, &count);
    cJSON *call = providers == NULL ? NULL : derivation_call(catalog, settings, contested, providers, count);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    service_reply reply = {SPISOR_OK, NULL, &refusal};
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    if (call != NULL) {
        status = routing_model_map_call(call, &reply);
        status = passes_over(catalog, prepared, status) ? pass_over(&reply, prepared, log)
                                                        : take_derived(catalog, &reply, status, prepared, log);
    }
    cJSON_Delete(reply.result);
    cJSON_Delete(call);
    spisor_memory_release(providers);
    spisor_refusal_release(&refusal);
    return status;
}

spisor_status routing_catalog_derive(const forebay_catalog *catalog, const catalog_round *round,
                                     catalog_prepared *prepared, cJSON *log) {
    int had_news = prepared->settings != NULL;
    spisor_status status = derive_once(catalog, round, prepared, log);
    return status == SPISOR_OK && had_news && prepared->settings == NULL ? derive_once(catalog, round, prepared, log) : status;
}

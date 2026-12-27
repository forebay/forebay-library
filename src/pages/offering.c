#include "pages/offering.h"

#include <string.h>

#include "answer_storage.h"
#include "pages/offers.h"

typedef struct offering {
    void **storage;
    forebay_pages_provider *providers;
    size_t count;
    /** The models of all providers, one provider's behind the other's. */
    forebay_pages_model *models;
    size_t model_count;
    int failed;
} offering;

static int is_said(const connector *of) {
    return of->listing != NULL;
}

static int is_listed(const offering *made, const char *provider) {
    for (size_t index = 0; index < made->count; index++) {
        if (made->providers[index].has_said && strcmp(made->providers[index].name, provider) == 0) {
            return 1;
        }
    }
    return 0;
}

static int holds(const forebay_pages_provider *provider, const char *model) {
    for (size_t index = 0; index < provider->model_count; index++) {
        if (strcmp(provider->models[index].model, model) == 0) {
            return 1;
        }
    }
    return 0;
}

static int add_model(void *context, const offer *offer) {
    offering *made = context;
    forebay_pages_provider *provider = &made->providers[made->count - 1];
    if (strcmp(offer->provider, provider->name) != 0 || holds(provider, offer->model)) {
        return 1;
    }
    forebay_pages_model *model = &made->models[made->model_count++];
    provider->model_count++;
    made->failed = !forebay_storage_joined(made->storage, (const char *[]){offer->provider, ":", offer->model, NULL}, &model->id) ||
                   !forebay_storage_text(made->storage, offer->name, &model->name) ||
                   !forebay_storage_text(made->storage, offer->model, &model->model);
    return !made->failed;
}

/** Adds what goes by the connector's name, from every connector of that name, or that it has not said. */
static int add_provider(const pages_state *pages, offering *made, const connector *of) {
    const char *name = is_said(of) ? offers_provider(of) : of->id;
    if (is_said(of) && is_listed(made, name)) {
        return 1;
    }
    forebay_pages_provider *added = &made->providers[made->count++];
    added->has_said = (uint32_t)is_said(of);
    added->models = &made->models[made->model_count];
    if (!forebay_storage_text(made->storage, name, &added->name)) {
        return 0;
    }
    if (added->has_said) {
        offers_each(pages, add_model, made);
    }
    return !made->failed;
}

static int count_model(void *context, const offer *offer) {
    size_t *count = context;
    (void)offer;
    (*count)++;
    return 1;
}

int offering_fill(const pages_state *pages, forebay_pages_offers_answer *answer) {
    const known *known = &pages->known;
    size_t model_count = 0;
    offers_each(pages, count_model, &model_count);
    offering made = {.storage = &answer->storage};
    made.providers = forebay_storage_array(&answer->storage, known->count + 1, sizeof *made.providers);
    made.models = forebay_storage_array(&answer->storage, model_count + 1, sizeof *made.models);
    if (made.providers == NULL || made.models == NULL) {
        return 0;
    }
    for (size_t index = 0; index < known->count; index++) {
        if (!add_provider(pages, &made, &known->connectors[index])) {
            return 0;
        }
    }
    answer->is_read = known->connectors != NULL;
    answer->providers = made.providers;
    answer->provider_count = made.count;
    return 1;
}

static int is_same_member(const cJSON *before, const cJSON *listing, const char *name) {
    const cJSON *said = cJSON_GetObjectItemCaseSensitive(before, name);
    const cJSON *says = cJSON_GetObjectItemCaseSensitive(listing, name);
    return (said == NULL && says == NULL) || cJSON_Compare(said, says, 1);
}

int offering_is_new(const cJSON *before, const cJSON *listing) {
    return before == NULL || !is_same_member(before, listing, "provider") || !is_same_member(before, listing, "models");
}

int offering_has_other_connectors(const known *before, const known *now) {
    if (before->connectors == NULL || before->count != now->count) {
        return 1;
    }
    for (size_t index = 0; index < now->count; index++) {
        if (strcmp(before->connectors[index].id, now->connectors[index].id) != 0) {
            return 1;
        }
    }
    return 0;
}

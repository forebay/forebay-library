#include "routing_model_entries.h"

#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "model_id.h"
#include "routing_arguments.h"
#include "routing_model_takes.h"
#include "spisor/definition.h"

#define MODEL_ENTRIES_SHAPE SPISOR_SHAPE_THROUGH(forebay_model_entries_argument, catalog_count)
#define MODEL_ENTRIES_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_model_entries_answer, storage)
#define PROFILE_DEFAULTS_SHAPE SPISOR_SHAPE_THROUGH(forebay_routing_profile, default_output)

/** A limit as an entry holds it: the model's own, else the profile's default when it has one. */
typedef struct entry_limit {
    uint32_t present;
    uint64_t value;
} entry_limit;

static entry_limit limit_of(uint32_t has_own, uint64_t own, int has_default, uint64_t fallback) {
    entry_limit limit = {0, 0};
    if (has_own) {
        limit.present = 1;
        limit.value = own;
    } else if (has_default) {
        limit.present = 1;
        limit.value = fallback;
    }
    return limit;
}

static size_t catalog_model_total(const forebay_catalog_provider *catalog, size_t count) {
    size_t total = 0;
    for (size_t index = 0; index < count; index++) {
        total += catalog[index].model_count;
    }
    return total;
}

static int is_entered(const forebay_model_source *sources, size_t count, const char *provider, const char *model) {
    for (size_t index = 0; index < count; index++) {
        if (strcmp(sources[index].model, model) == 0 && strcmp(sources[index].provider, provider) == 0) {
            return 1;
        }
    }
    return 0;
}

static int fill_entry(void **storage, forebay_catalog_model *entry, const forebay_catalog_model *model,
                      const forebay_routing_profile *profile) {
    int has_defaults = spisor_has_shape(profile->size, PROFILE_DEFAULTS_SHAPE);
    entry_limit context = limit_of(model->has_context, model->context, has_defaults,
                                   has_defaults ? profile->default_context : 0);
    entry_limit output = limit_of(model->has_output, model->output, has_defaults,
                                  has_defaults ? profile->default_output : 0);
    entry->has_context = context.present;
    entry->context = context.value;
    entry->has_output = output.present;
    entry->output = output.value;
    return forebay_storage_text(storage, forebay_is_text(model->name) ? model->name : model->id, &entry->name) &&
           routing_copy_takes(storage, model, entry);
}

/** The providers an own id must not begin with, those of the catalog and those that left; NULL when memory runs out. */
static const char **known_providers(void **storage, const forebay_catalog_provider *catalog, size_t catalog_count,
                                    const char *const *gone, size_t gone_count) {
    const char **known = forebay_storage_array(storage, catalog_count + gone_count + 1, sizeof *known);
    for (size_t index = 0; known != NULL && index < catalog_count + gone_count; index++) {
        known[index] = index < catalog_count ? catalog[index].provider : gone[index - catalog_count];
    }
    return known;
}

/** Has each entry go by the id it is listed under; 0 when memory runs out. */
static int fill_ids(void **storage, forebay_catalog_model *entries, const forebay_model_source *sources, size_t count,
                    const char *const *known, size_t known_count) {
    for (size_t index = 0; index < count; index++) {
        const forebay_model_source *source = &sources[index];
        forebay_catalog_model *entry = &entries[index];
        entry->id = source->model;
        if ((model_id_is_shared(sources, count, index) || model_id_names_one_of(source->model, known, known_count)) &&
            (!forebay_storage_joined(storage, (const char *[]){source->provider, ":", source->model, NULL}, &entry->id) ||
             !forebay_storage_joined(storage, (const char *[]){entry->name, " (", source->provider, ")", NULL}, &entry->name))) {
            return 0;
        }
    }
    return 1;
}

int routing_fill_model_entries(void **storage, const forebay_routing_profile *profile,
                               const forebay_catalog_provider *catalog, size_t catalog_count, const char *const *gone,
                               size_t gone_count, routing_entry_list *list) {
    size_t total = catalog_model_total(catalog, catalog_count);
    forebay_catalog_model *filled = forebay_storage_array(storage, total, sizeof *filled);
    forebay_model_source *sources = forebay_storage_array(storage, total, sizeof *sources);
    const char **known = known_providers(storage, catalog, catalog_count, gone, gone_count);
    size_t count = 0;
    if (known == NULL || (total > 0 && (filled == NULL || sources == NULL))) {
        return 0;
    }
    for (size_t provider = 0; provider < catalog_count; provider++) {
        const forebay_catalog_provider *offered = &catalog[provider];
        for (size_t index = 0; index < offered->model_count; index++) {
            const forebay_catalog_model *model = &offered->models[index];
            if (is_entered(sources, count, offered->provider, model->id)) {
                continue;
            }
            if (!fill_entry(storage, &filled[count], model, profile) ||
                !forebay_storage_text(storage, offered->provider, &sources[count].provider) ||
                !forebay_storage_text(storage, model->id, &sources[count].model)) {
                return 0;
            }
            count++;
        }
    }
    *list = (routing_entry_list){filled, sources, count};
    return fill_ids(storage, filled, sources, count, known, catalog_count + gone_count);
}

spisor_status routing_model_entries(void *context, const forebay_model_entries_argument *argument,
                                    forebay_model_entries_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, MODEL_ENTRIES_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, MODEL_ENTRIES_ANSWER_SHAPE,
                                        answer->entry_count | answer->entry_source_count)) {
        return spisor_refuse_shape(refusal, "routing's model_entries");
    }
    if (!routing_is_profile(argument->profile, 0)) {
        return forebay_refuse_member(refusal, "the profile", "complete, with every text set");
    }
    if (!routing_is_catalog(argument->catalog, argument->catalog_count)) {
        return forebay_refuse_member(refusal, "the catalog", "complete, with every text set");
    }
    routing_entry_list list = {NULL, NULL, 0};
    if (!routing_fill_model_entries(&answer->storage, argument->profile, argument->catalog, argument->catalog_count, NULL, 0, &list)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, MODEL_ENTRIES_ANSWER_SHAPE);
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->entries = list.entries;
    answer->entry_count = list.count;
    answer->entry_sources = list.sources;
    answer->entry_source_count = list.count;
    return SPISOR_OK;
}

void routing_release_model_entries_answer(void *context, forebay_model_entries_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, MODEL_ENTRIES_ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, MODEL_ENTRIES_ANSWER_SHAPE);
    }
}

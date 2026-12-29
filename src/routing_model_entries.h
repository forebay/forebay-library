#ifndef ROUTING_MODEL_ENTRIES_H
#define ROUTING_MODEL_ENTRIES_H

#include "forebay/routing.h"

spisor_status routing_model_entries(void *context, const forebay_model_entries_argument *argument,
                                    forebay_model_entries_answer *answer, spisor_refusal *refusal);
void routing_release_model_entries_answer(void *context, forebay_model_entries_answer *answer);

/** The entries `model_entries` lists over a catalog, and whose model each is, `count` of both. */
typedef struct routing_entry_list {
    const forebay_catalog_model *entries;
    const forebay_model_source *sources;
    size_t count;
} routing_entry_list;

/**
 * Fills `list`, owned by `*storage`, over the catalog and the names of the `gone_count` providers that left, whose full ids are
 * theirs still; 0 when memory runs out.
 */
int routing_fill_model_entries(void **storage, const forebay_routing_profile *profile,
                               const forebay_catalog_provider *catalog, size_t catalog_count, const char *const *gone,
                               size_t gone_count, routing_entry_list *list);

#endif

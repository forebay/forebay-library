#ifndef MODEL_ID_H
#define MODEL_ID_H

#include <stddef.h>

#include "forebay/routing.h"

/**
 * @file
 * The ids models are offered under. A model's full id is its provider's name, a colon and the model's own id, and names
 * that provider's model whoever else offers it. A model one provider offers is listed under its own id, and one that a
 * second offers too under its full id for each.
 */

/** Whether a provider may go by `name`: no colon, which ends it in a full id, and no slash, which parts an application's ids. */
int model_id_is_provider_name(const char *name);

/** Whether `id` is the full id of the source's model. */
int model_id_is_full(const char *id, const forebay_model_source *source);

/** Whether `id` is the source's model by its own id or its full one. */
int model_id_means(const char *id, const forebay_model_source *source);

/** Whether the `at`th source is listed under its full id, since its own id could mean another's model too. */
int model_id_needs_full(const forebay_model_source *sources, size_t count, size_t at);

#endif

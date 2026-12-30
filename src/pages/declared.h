#ifndef FOREBAY_PAGES_DECLARED_H
#define FOREBAY_PAGES_DECLARED_H

#include "cJSON.h"

/**
 * @file
 * What a connector's manifest declares of its actions and what its listing answers, in the shapes spisor/library's
 * CONTENT.md gives under "What an action says of itself". `runtime` checked a manifest already, so it is only read here;
 * an answer is the connector's own and may be anything.
 */

/** The member's text, NULL when there is none or it is empty. */
const char *declared_text(const cJSON *json, const char *name);

int declared_is_set(const cJSON *json, const char *name);

/** Whether the list `name` of texts holds `text`. */
int declared_has(const cJSON *json, const char *name, const char *text);

/** What people call the plugin: its display name, else its id; never NULL. */
const char *declared_name(const cJSON *manifest);

/** The action `id` of a manifest, NULL when it declares none. */
const cJSON *declared_action(const cJSON *manifest, const char *id);

/** The action that lists what the plugin manages, NULL for a plugin that lists nothing. */
const cJSON *declared_listing(const cJSON *manifest);

/** What the action is called: its label, else its id. */
const char *declared_label(const cJSON *action);

/** Whether the action is offered at an item that stands as `state` says. */
int declared_is_for(const cJSON *action, const char *state);

/** The entry `id` of those an action has ready to pick, NULL when there is none. */
const cJSON *declared_ready(const cJSON *action, const char *id);

/** The id of the item that picking the entry adds, NULL when the action does not say. */
const char *declared_added_by(const cJSON *action, const cJSON *entry);

/** Whether the user still has to give `input` once the entry is picked. */
int declared_leaves_open(const cJSON *entry, const char *input);

/** The first account behind an item, NULL for an item that names none and so is one itself. An entry that is no object is none. */
const cJSON *declared_first_account(const cJSON *item);

/** The one after it, NULL for the last. */
const cJSON *declared_next_account(const cJSON *account);

/** The account `id` of those behind an item, NULL when it names none. */
const cJSON *declared_account(const cJSON *item, const char *id);

/** The item `id` of a listing, NULL when it lists none. */
const cJSON *declared_item(const cJSON *listing, const char *id);

#endif

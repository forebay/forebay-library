#ifndef WIRE_READ_H
#define WIRE_READ_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"

/**
 * Lenient reads of a parsed wire body, each treating a member of the wrong type as absent, as the translator's
 * `asString` and the others do. A member read is NULL or 0 when it is absent, JSON null or of another type.
 */

/** The array and the length of a static list of keys, as the key-list parameters take them. */
#define WIRE_KEYS_OF(keys) keys, sizeof keys / sizeof keys[0]

/** The text of a JSON string, "" for anything else. */
const char *wire_string_or_empty(const cJSON *item);

/** The member of an object, NULL when absent. */
const cJSON *wire_member(const cJSON *object, const char *key);

/** The text of a JSON string, else NULL. */
const char *wire_string(const cJSON *item);

/** The item when it is a JSON object, else NULL. */
const cJSON *wire_map(const cJSON *item);

/** The item when it is a JSON array, else NULL. */
const cJSON *wire_list(const cJSON *item);

/** Whether the item is a boolean, setting `*value`. */
int wire_boolean(const cJSON *item, uint32_t *value);

/** Whether the item is a number whose integer part is a count from 0 to 2^53, setting `*value` to that part. */
int wire_integer(const cJSON *item, uint64_t *value);

/** Whether the item is a number, setting `*value`. */
int wire_number(const cJSON *item, double *value);

/** How many items of an array are objects. */
size_t wire_map_count(const cJSON *list);

/** The next object of an array after `previous`, the first when it is NULL; NULL after the last. */
const cJSON *wire_next_map(const cJSON *list, const cJSON *previous);

#endif

#ifndef USAGE_MAP_H
#define USAGE_MAP_H

#include <stddef.h>

#include "cJSON.h"
#include "forebay/ir.h"
#include "wire_reader.h"
#include "wire_writer.h"

/**
 * One count of a wire format's usage object: the member `key`, inside the object member `within` when that is not
 * NULL, and the forebay_ir_usage count it reads as, by the offsets of its `has_` flag and its value.
 */
typedef struct usage_field {
    const char *within;
    const char *key;
    size_t has_offset;
    size_t count_offset;
} usage_field;

/** The usage_field of `key` reading as the forebay_ir_usage count `member`. */
#define USAGE_FIELD(within, key, member) \
    {within, key, offsetof(forebay_ir_usage, has_##member), offsetof(forebay_ir_usage, member)}

/**
 * A wire format's usage counts, in the order they are written; whether the members no field reads are kept in the
 * usage's `extensions` under the service's own note `extra_key`, a member of a `within` object by itself inside a
 * record of that name, any other whole; and whether the wire's input count holds the cache reads and the cache
 * creation, which the IR's does not.
 */
typedef struct usage_map {
    const usage_field *fields;
    size_t count;
    int keeps_unread;
    int input_holds_cache_reads;
    const char *extra_key;
} usage_map;

/**
 * The usage of a wire usage object, each field a count from 0 to 2^53 present and any other absent, the cached tokens
 * taken out of the input for a map whose input holds them; NULL when `wire` is no object, and once memory has run out.
 * `*cached_past_input` is set to 1, the input left as the wire gave it, when the cached tokens are more than an
 * input that holds them.
 */
forebay_ir_usage *usage_decode(wire_reader *reader, const usage_map *map, const cJSON *wire,
                               int *cached_past_input);

/**
 * The wire object of IR usage, holding the counts that are present in the map's order, the cache reads and the cache
 * creation added to the input for a map whose input holds them, then, for a map that keeps what it does not read, the
 * usage's extensions, a record merged into the object of its name. NULL once the writer failed.
 */
cJSON *usage_encode(wire_writer *writer, const usage_map *map, const forebay_ir_usage *usage);

/** Copies as much of a usage as both sides know, as this library's own shape. */
void usage_copy(forebay_ir_usage *copy, const forebay_ir_usage *usage);

/** `later`, each count it lacks taken from `earlier`, as a stream's final usage carries what its start reported. */
void usage_merge(forebay_ir_usage *merged, const forebay_ir_usage *earlier, const forebay_ir_usage *later);

/** Whether a usage holds any count. */
int usage_is_counted(const forebay_ir_usage *usage);

#endif

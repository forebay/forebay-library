#ifndef INDEX_MAP_H
#define INDEX_MAP_H

#include <stddef.h>
#include <stdint.h>

/** The most entries a stream may fill a table with, far past what one answer holds: each is searched for every new one. */
#define INDEX_MAP_MOST_OF_A_STREAM 4096u

/** One key and the index it maps to. */
typedef struct index_entry {
    uint64_t key;
    uint64_t index;
} index_entry;

/**
 * Keys mapped to indexes, in the order they were put, a stream handle's state. A feed works on a copy of the handle's
 * map that shares its entries until the first put, which gives the copy entries of its own, so a feed that fails
 * leaves the handle's map as it was. All zero is empty; index_map_settle frees what a map holds.
 */
typedef struct index_map {
    index_entry *entries;
    size_t count;
    size_t capacity;
} index_map;

/** Whether the map holds `key`, setting `*index` to what it maps to. */
int index_map_find(const index_map *map, uint64_t key, uint64_t *index);

/** Appends `key` mapped to `index` to a feed's copy of `held`; 0 when memory runs out, the copy unchanged. */
int index_map_put(index_map *copy, const index_map *held, uint64_t key, uint64_t index);

/**
 * Ends a feed: with `keep` 1 the copy becomes the held map, the held one's entries freed when the copy has its own;
 * with `keep` 0 the copy's own entries are freed and the held map stays.
 */
void index_map_settle(index_map *held, index_map *copy, int keep);

#endif

#include "index_map.h"

#include <string.h>

#include "spisor/allocation.h"

#define FIRST_CAPACITY 4u

int index_map_find(const index_map *map, uint64_t key, uint64_t *index) {
    for (size_t at = 0; at < map->count; at++) {
        if (map->entries[at].key == key) {
            *index = map->entries[at].index;
            return 1;
        }
    }
    return 0;
}

/** The capacity one more entry needs: what there is while it has room, else twice that. */
static size_t capacity_for_one_more(const index_map *map) {
    if (map->count < map->capacity) {
        return map->capacity;
    }
    return map->capacity < FIRST_CAPACITY ? FIRST_CAPACITY : map->capacity * 2;
}

/** Room for one more entry in the copy, entries of its own taken when it still shares the held map's. */
static int make_room(index_map *copy, const index_map *held) {
    int shares = copy->entries != NULL && copy->entries == held->entries;
    size_t capacity = capacity_for_one_more(copy);
    if (!shares && capacity == copy->capacity) {
        return 1;
    }
    if (capacity > SIZE_MAX / sizeof(index_entry)) {
        return 0;
    }
    index_entry *grown = shares ? spisor_memory_allocate(capacity * sizeof *grown)
                                : spisor_memory_reallocate(copy->entries, capacity * sizeof *grown);
    if (grown == NULL) {
        return 0;
    }
    if (shares && copy->count > 0) {
        memcpy(grown, copy->entries, copy->count * sizeof *grown);
    }
    copy->entries = grown;
    copy->capacity = capacity;
    return 1;
}

int index_map_put(index_map *copy, const index_map *held, uint64_t key, uint64_t index) {
    if (!make_room(copy, held)) {
        return 0;
    }
    copy->entries[copy->count].key = key;
    copy->entries[copy->count].index = index;
    copy->count++;
    return 1;
}

void index_map_settle(index_map *held, index_map *copy, int keep) {
    int own = copy->entries != held->entries;
    if (keep) {
        if (own) {
            spisor_memory_release(held->entries);
        }
        *held = *copy;
    } else if (own) {
        spisor_memory_release(copy->entries);
    }
    *copy = (index_map){NULL, 0, 0};
}

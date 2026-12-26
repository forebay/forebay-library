#include "pages/id_set.h"

#include <stdint.h>
#include <string.h>

#include "spisor/allocation.h"

#define FIRST_CAPACITY 64
#define FNV_OFFSET 2166136261u
#define FNV_PRIME 16777619u

static uint32_t hash_of(const char *id) {
    uint32_t hash = FNV_OFFSET;
    for (const unsigned char *byte = (const unsigned char *)id; *byte != '\0'; byte++) {
        hash = (hash ^ *byte) * FNV_PRIME;
    }
    return hash;
}

/** The slot that holds the id, else the empty one it belongs in. `capacity` is a power of two with a free slot. */
static const char **slot_of(const char **slots, size_t capacity, const char *id) {
    size_t at = hash_of(id) & (capacity - 1);
    while (slots[at] != NULL && strcmp(slots[at], id) != 0) {
        at = (at + 1) & (capacity - 1);
    }
    return &slots[at];
}

static int grow(id_set *set) {
    size_t capacity = set->capacity == 0 ? FIRST_CAPACITY : set->capacity * 2;
    const char **slots = spisor_memory_allocate_zeroed(capacity, sizeof *slots);
    if (slots == NULL) {
        return 0;
    }
    for (size_t index = 0; index < set->capacity; index++) {
        if (set->slots[index] != NULL) {
            *slot_of(slots, capacity, set->slots[index]) = set->slots[index];
        }
    }
    spisor_memory_release(set->slots);
    set->slots = slots;
    set->capacity = capacity;
    return 1;
}

id_set_added id_set_add(id_set *set, const char *id) {
    if (set->count * 2 >= set->capacity && !grow(set)) {
        return ID_SET_OUT_OF_MEMORY;
    }
    const char **slot = slot_of(set->slots, set->capacity, id);
    if (*slot != NULL) {
        return ID_STANDS_ALREADY;
    }
    *slot = id;
    set->count++;
    return ID_ADDED;
}

void id_set_free(id_set *set) {
    spisor_memory_release(set->slots);
    memset(set, 0, sizeof *set);
}

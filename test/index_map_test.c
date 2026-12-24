#include "support.h"

#include "index_map.h"
#include "spisor/allocation.h"

/**
 * @file
 * The table a stream's handle keeps, through feeds as a decoder runs them: each works on a copy of the held table and
 * ends by keeping it or not. However the entries are spread over the feeds, the table holds room for no more than twice
 * as many as it has.
 */

#define ENTRIES 5000u
#define LEAST_ROOM 4u

static int has_too_much_room(const index_map *map) {
    return map->capacity > LEAST_ROOM && map->capacity > 2 * map->count;
}

/** Puts `per_feed` entries in each feed, until there are ENTRIES or the table outgrew them. */
static void grows_with_its_entries(uint64_t per_feed) {
    index_map held = {NULL, 0, 0};
    uint64_t next = 0;
    while (next < ENTRIES && !has_too_much_room(&held)) {
        index_map copy = held;
        for (uint64_t put = 0; put < per_feed; put++, next++) {
            if (!index_map_put(&copy, &held, next, next + 1)) {
                support_fail("a put", "ran out of memory");
            }
        }
        index_map_settle(&held, &copy, 1);
    }
    if (has_too_much_room(&held)) {
        support_failf("room", "with %d entries a feed, %d entries have room for %d", (int)per_feed, (int)held.count,
                      (int)held.capacity);
    }
    for (uint64_t key = 0; key < next; key++) {
        uint64_t index = 0;
        if (!index_map_find(&held, key, &index) || index != key + 1) {
            support_failf("find", "lost the entry %d", (int)key);
            break;
        }
    }
    spisor_memory_release(held.entries);
}

static void a_feed_that_fails_leaves_the_held_table_alone(void) {
    index_map held = {NULL, 0, 0};
    index_map copy = held;
    uint64_t index = 0;
    index_map_put(&copy, &held, 1, 1);
    index_map_settle(&held, &copy, 1);
    copy = held;
    index_map_put(&copy, &held, 2, 2);
    index_map_settle(&held, &copy, 0);
    if (held.count != 1 || !index_map_find(&held, 1, &index) || index_map_find(&held, 2, &index)) {
        support_fail("a failed feed", "changed the held table");
    }
    spisor_memory_release(held.entries);
}

int main(void) {
    grows_with_its_entries(1);
    grows_with_its_entries(3);
    grows_with_its_entries(ENTRIES);
    a_feed_that_fails_leaves_the_held_table_alone();
    return support_summary("index_map_test");
}

#ifndef STOP_REASON_MAP_H
#define STOP_REASON_MAP_H

#include <stddef.h>

/** The IR stop reason of a wire reason a map does not name, and of none. */
#define STOP_REASON_UNMAPPED "error"

/** One wire reason a format writes and the IR stop reason it reads as. */
typedef struct stop_reason_pair {
    const char *wire;
    const char *ir;
} stop_reason_pair;

/**
 * A wire format's finish reasons: the pairs, in the order a wire reason is chosen for an IR one, and `unmatched_wire`,
 * the wire reason of an IR reason no pair names.
 */
typedef struct stop_reason_map {
    const stop_reason_pair *pairs;
    size_t count;
    const char *unmatched_wire;
} stop_reason_map;

/** The IR stop reason of a wire one, static text: a pair's, or STOP_REASON_UNMAPPED for any other and for NULL. */
const char *stop_reason_to_ir(const stop_reason_map *map, const char *wire_reason);

/** The wire reason of an IR one, static text: the first pair's that reads as it, else the map's `unmatched_wire`. */
const char *stop_reason_to_wire(const stop_reason_map *map, const char *ir_reason);

#endif

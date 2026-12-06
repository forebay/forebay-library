#include "stop_reason_map.h"

#include <string.h>

const char *stop_reason_to_ir(const stop_reason_map *map, const char *wire_reason) {
    for (size_t index = 0; wire_reason != NULL && index < map->count; index++) {
        if (strcmp(map->pairs[index].wire, wire_reason) == 0) {
            return map->pairs[index].ir;
        }
    }
    return STOP_REASON_UNMAPPED;
}

const char *stop_reason_to_wire(const stop_reason_map *map, const char *ir_reason) {
    for (size_t index = 0; ir_reason != NULL && index < map->count; index++) {
        if (strcmp(map->pairs[index].ir, ir_reason) == 0) {
            return map->pairs[index].wire;
        }
    }
    return map->unmatched_wire;
}

#include "usage_map.h"

#include "wire_read.h"

static uint32_t *has_of(forebay_ir_usage *usage, const usage_field *field) {
    return (uint32_t *)((char *)usage + field->has_offset);
}

static uint64_t *count_of(forebay_ir_usage *usage, const usage_field *field) {
    return (uint64_t *)((char *)usage + field->count_offset);
}

static uint32_t has_in(const forebay_ir_usage *usage, const usage_field *field) {
    return *(const uint32_t *)((const char *)usage + field->has_offset);
}

static uint64_t count_in(const forebay_ir_usage *usage, const usage_field *field) {
    return *(const uint64_t *)((const char *)usage + field->count_offset);
}

static const cJSON *holder_of(const cJSON *wire, const usage_field *field) {
    return field->within == NULL ? wire : wire_map(wire_member(wire, field->within));
}

const forebay_ir_usage *usage_decode(wire_reader *reader, const usage_map *map, const cJSON *wire) {
    if (wire_map(wire) == NULL) {
        return NULL;
    }
    forebay_ir_usage *usage = wire_take(reader, 1, sizeof *usage);
    for (size_t index = 0; usage != NULL && index < map->count; index++) {
        const usage_field *field = &map->fields[index];
        *has_of(usage, field) = (uint32_t)wire_integer(wire_member(holder_of(wire, field), field->key),
                                                       count_of(usage, field));
    }
    return usage;
}

/** The object a field is written into: the usage object, or its `within` member, added on first use. */
static cJSON *holder_for(wire_writer *writer, cJSON *wire, const usage_field *field) {
    if (field->within == NULL || wire == NULL) {
        return wire;
    }
    cJSON *within = cJSON_GetObjectItemCaseSensitive(wire, field->within);
    if (within == NULL) {
        wire_set(writer, wire, field->within, wire_new_object(writer));
        within = cJSON_GetObjectItemCaseSensitive(wire, field->within);
    }
    return within;
}

cJSON *usage_encode(wire_writer *writer, const usage_map *map, const forebay_ir_usage *usage) {
    cJSON *wire = wire_new_object(writer);
    for (size_t index = 0; index < map->count; index++) {
        const usage_field *field = &map->fields[index];
        if (has_in(usage, field)) {
            wire_set_count(writer, holder_for(writer, wire, field), field->key, count_in(usage, field));
        }
    }
    return wire;
}

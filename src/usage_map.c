#include "usage_map.h"

#include <string.h>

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

/** Whether a field reads the member `key` of the object `within`, NULL for the usage object itself. */
static int is_read(const usage_map *map, const char *within, const char *key) {
    for (size_t index = 0; index < map->count; index++) {
        const usage_field *field = &map->fields[index];
        int same_holder = within == NULL ? field->within == NULL
                                         : field->within != NULL && strcmp(field->within, within) == 0;
        if (same_holder && strcmp(field->key, key) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether `key` names an object some field reads a member of. */
static int is_holder(const usage_map *map, const char *key) {
    for (size_t index = 0; index < map->count; index++) {
        if (map->fields[index].within != NULL && strcmp(map->fields[index].within, key) == 0) {
            return 1;
        }
    }
    return 0;
}

/** The members of a holder no field reads, as a record; NULL for none. */
static const spisor_value *unread_of_holder(wire_reader *reader, const usage_map *map, const cJSON *holder) {
    wire_extension_list unread;
    wire_extensions_begin(reader, &unread, (size_t)cJSON_GetArraySize(holder), 0);
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, holder) {
        if (!is_read(map, holder->string, member->string)) {
            wire_extensions_put_json(reader, &unread, member->string, member);
        }
    }
    return wire_extensions_finish(reader, &unread);
}

static const spisor_value *unread_of(wire_reader *reader, const usage_map *map, const cJSON *wire) {
    wire_extension_list unread;
    wire_extensions_begin(reader, &unread, (size_t)cJSON_GetArraySize(wire), 0);
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, wire) {
        if (is_holder(map, member->string) && cJSON_IsObject(member)) {
            const spisor_value *record = unread_of_holder(reader, map, member);
            if (record != NULL) {
                wire_extensions_put_value(reader, &unread, member->string, record);
            }
        } else if (!is_read(map, NULL, member->string)) {
            wire_extensions_put_json(reader, &unread, member->string, member);
        }
    }
    return wire_extensions_finish(reader, &unread);
}

/** Takes the cache reads and the cache creation out of an input that holds them, or says they are more than it. */
static void separate_cached(forebay_ir_usage *usage, int *cached_past_input) {
    uint64_t cached = (usage->has_cache_read_input_tokens ? usage->cache_read_input_tokens : 0) +
                      (usage->has_cache_creation_input_tokens ? usage->cache_creation_input_tokens : 0);
    if (!usage->has_input_tokens) {
        return;
    }
    if (cached > usage->input_tokens) {
        *cached_past_input = 1;
    } else {
        usage->input_tokens -= cached;
    }
}

forebay_ir_usage *usage_decode(wire_reader *reader, const usage_map *map, const cJSON *wire,
                               int *cached_past_input) {
    if (wire_map(wire) == NULL) {
        return NULL;
    }
    forebay_ir_usage *usage = wire_take(reader, 1, sizeof *usage);
    if (usage != NULL) {
        usage->size = sizeof *usage;
    }
    for (size_t index = 0; usage != NULL && index < map->count; index++) {
        const usage_field *field = &map->fields[index];
        *has_of(usage, field) = (uint32_t)wire_integer(wire_member(holder_of(wire, field), field->key),
                                                       count_of(usage, field));
    }
    const spisor_value *unread = usage != NULL && map->keeps_unread ? unread_of(reader, map, wire) : NULL;
    if (unread != NULL) {
        wire_extension_list kept;
        wire_extensions_begin(reader, &kept, 1, 0);
        wire_extensions_put_value(reader, &kept, map->extra_key, unread);
        usage->extensions = wire_extensions_finish(reader, &kept);
    }
    if (usage != NULL && map->input_holds_cache_reads) {
        separate_cached(usage, cached_past_input);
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

/** Sets each member the service kept, a record into the object of its name when there is one. */
static void set_unread(wire_writer *writer, cJSON *wire, const spisor_value *extensions) {
    if (wire_value_of_kind(extensions, SPISOR_VALUE_RECORD) == NULL) {
        return;
    }
    for (size_t index = 0; index < extensions->count; index++) {
        const spisor_entry *entry = &extensions->entries[index];
        cJSON *holder = wire == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(wire, entry->key);
        if (cJSON_IsObject(holder) && entry->value.kind == SPISOR_VALUE_RECORD) {
            wire_set_record(writer, holder, &entry->value, "a usage's extensions");
        } else {
            wire_set_value(writer, wire, entry->key, &entry->value, "a usage's extensions");
        }
    }
}

cJSON *usage_encode(wire_writer *writer, const usage_map *map, const forebay_ir_usage *ir_usage) {
    forebay_ir_usage written = *ir_usage;
    const forebay_ir_usage *usage = &written;
    if (map->input_holds_cache_reads && written.has_input_tokens) {
        written.input_tokens += written.has_cache_read_input_tokens ? written.cache_read_input_tokens : 0;
        written.input_tokens += written.has_cache_creation_input_tokens ? written.cache_creation_input_tokens : 0;
    }
    cJSON *wire = wire_new_object(writer);
    for (size_t index = 0; index < map->count; index++) {
        const usage_field *field = &map->fields[index];
        if (has_in(usage, field)) {
            wire_set_count(writer, holder_for(writer, wire, field), field->key, count_in(usage, field));
        }
    }
    if (map->keeps_unread) {
        set_unread(writer, wire, wire_extension_of(usage->extensions, map->extra_key));
    }
    return wire;
}

#define TAKE_MISSING(merged, earlier, member)                    \
    if (!(merged)->has_##member && (earlier)->has_##member) { \
        (merged)->has_##member = 1;                           \
        (merged)->member = (earlier)->member;                 \
    }

void usage_copy(forebay_ir_usage *copy, const forebay_ir_usage *usage) {
    size_t known = usage->size < sizeof *copy ? usage->size : sizeof *copy;
    memset(copy, 0, sizeof *copy);
    memcpy(copy, usage, known);
    copy->size = sizeof *copy;
}

void usage_merge(forebay_ir_usage *merged, const forebay_ir_usage *earlier, const forebay_ir_usage *later) {
    usage_copy(merged, later);
    TAKE_MISSING(merged, earlier, cache_creation_input_tokens)
    TAKE_MISSING(merged, earlier, cache_read_input_tokens)
    TAKE_MISSING(merged, earlier, input_tokens)
    TAKE_MISSING(merged, earlier, output_tokens)
    TAKE_MISSING(merged, earlier, reasoning_tokens)
    TAKE_MISSING(merged, earlier, total_tokens)
}

int usage_is_counted(const forebay_ir_usage *usage) {
    return usage->has_cache_creation_input_tokens || usage->has_cache_read_input_tokens || usage->has_input_tokens ||
           usage->has_output_tokens || usage->has_reasoning_tokens || usage->has_total_tokens;
}

#include "wire_reader.h"

#include <math.h>
#include <string.h>

#include "answer_storage.h"

static const spisor_value null_value = {SPISOR_VALUE_NULL, 0, 0, NULL, 0, NULL, NULL, 0};

const spisor_value *wire_null_value(void) {
    return &null_value;
}

void *wire_take(wire_reader *reader, size_t count, size_t size) {
    if (reader->out_of_memory) {
        return NULL;
    }
    void *taken = forebay_storage_array(reader->storage, count, size);
    if (taken == NULL && count > 0) {
        reader->out_of_memory = 1;
    }
    return taken;
}

const char *wire_copy_text(wire_reader *reader, const char *text) {
    if (text == NULL || reader->out_of_memory) {
        return NULL;
    }
    const char *copy = NULL;
    if (!forebay_storage_text(reader->storage, text, &copy)) {
        reader->out_of_memory = 1;
    }
    return copy;
}

static void fill_list(wire_reader *reader, const cJSON *json, spisor_value *target) {
    size_t count = (size_t)cJSON_GetArraySize(json);
    spisor_value *items = wire_take(reader, count, sizeof *items);
    size_t index = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, json) {
        if (items == NULL) {
            return;
        }
        wire_fill_value(reader, item, &items[index++]);
    }
    target->kind = SPISOR_VALUE_LIST;
    target->items = items;
    target->count = count;
}

static int is_skipped(const cJSON *member, const char *skipped_key) {
    return skipped_key != NULL && strcmp(member->string, skipped_key) == 0;
}

static size_t members_except(const cJSON *record, const char *skipped_key) {
    size_t count = 0;
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, record) {
        count += is_skipped(member, skipped_key) ? 0u : 1u;
    }
    return count;
}

static void fill_record(wire_reader *reader, const cJSON *json, const char *skipped_key, spisor_value *target) {
    size_t count = members_except(json, skipped_key);
    spisor_entry *entries = wire_take(reader, count, sizeof *entries);
    size_t index = 0;
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, json) {
        if (is_skipped(member, skipped_key)) {
            continue;
        }
        if (entries == NULL) {
            return;
        }
        entries[index].key_length = strlen(member->string);
        entries[index].key = wire_copy_text(reader, member->string);
        wire_fill_value(reader, member, &entries[index].value);
        index++;
    }
    target->kind = SPISOR_VALUE_RECORD;
    target->entries = entries;
    target->count = count;
}

void wire_fill_value(wire_reader *reader, const cJSON *json, spisor_value *target) {
    if (reader->out_of_memory) {
        return;
    }
    if (cJSON_IsBool(json)) {
        target->kind = SPISOR_VALUE_BOOLEAN;
        target->boolean = cJSON_IsTrue(json) ? 1 : 0;
    } else if (cJSON_IsNumber(json) && isfinite(json->valuedouble)) {
        target->kind = SPISOR_VALUE_NUMBER;
        target->number = json->valuedouble;
    } else if (cJSON_IsString(json)) {
        target->kind = SPISOR_VALUE_TEXT;
        target->length = strlen(json->valuestring);
        target->text = wire_copy_text(reader, json->valuestring);
    } else if (cJSON_IsArray(json)) {
        fill_list(reader, json, target);
    } else if (cJSON_IsObject(json)) {
        fill_record(reader, json, NULL, target);
    } else {
        target->kind = SPISOR_VALUE_NULL;
    }
}

const spisor_value *wire_copy_value(wire_reader *reader, const cJSON *json) {
    spisor_value *value = wire_take(reader, 1, sizeof *value);
    if (value != NULL) {
        wire_fill_value(reader, json, value);
    }
    return value;
}

const spisor_value *wire_copy_record_without(wire_reader *reader, const cJSON *record,
                                             const char *skipped_key) {
    spisor_value *value = wire_take(reader, 1, sizeof *value);
    if (value != NULL) {
        fill_record(reader, record, skipped_key, value);
    }
    return value;
}

static void entries_begin(wire_reader *reader, wire_entry_list *list, size_t capacity) {
    list->capacity = capacity;
    list->entries = wire_take(reader, capacity, sizeof *list->entries);
    list->count = 0;
}

void wire_extensions_begin(wire_reader *reader, wire_extension_list *list, size_t translator_keys,
                           size_t wire_members) {
    entries_begin(reader, &list->notes, translator_keys + 1);
    entries_begin(reader, &list->unconsumed, wire_members);
}

/** The entry of `key`, added when it is not there; NULL once memory has run out or the list is full. */
static spisor_entry *entry_for(wire_reader *reader, wire_entry_list *list, const char *key) {
    if (list->entries == NULL || reader->out_of_memory) {
        return NULL;
    }
    for (size_t index = 0; index < list->count; index++) {
        if (strcmp(list->entries[index].key, key) == 0) {
            return &list->entries[index];
        }
    }
    if (list->count == list->capacity) {
        return NULL;
    }
    spisor_entry *added = &list->entries[list->count++];
    added->key = wire_copy_text(reader, key);
    added->key_length = strlen(key);
    return added;
}

void wire_extensions_put_value(wire_reader *reader, wire_extension_list *list, const char *key,
                               const spisor_value *value) {
    spisor_entry *entry = entry_for(reader, &list->notes, key);
    if (entry != NULL && value != NULL) {
        entry->value = *value;
    }
}

void wire_extensions_put_flag(wire_reader *reader, wire_extension_list *list, const char *key) {
    spisor_value flag = {SPISOR_VALUE_BOOLEAN, 1, 0, NULL, 0, NULL, NULL, 0};
    wire_extensions_put_value(reader, list, key, &flag);
}

void wire_extensions_put_json(wire_reader *reader, wire_extension_list *list, const char *key,
                              const cJSON *json) {
    spisor_value value = {0};
    if (json != NULL) {
        wire_fill_value(reader, json, &value);
    } else {
        value = *wire_null_value();
    }
    wire_extensions_put_value(reader, list, key, &value);
}

static int is_among(const char *key, const char *const *keys, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (strcmp(key, keys[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

static void put_unconsumed_into(wire_reader *reader, wire_entry_list *list, const cJSON *wire,
                                const char *const *consumed, size_t consumed_count) {
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, wire) {
        if (is_among(member->string, consumed, consumed_count)) {
            continue;
        }
        spisor_entry *entry = entry_for(reader, list, member->string);
        if (entry != NULL) {
            entry->value = (spisor_value){0};
            wire_fill_value(reader, member, &entry->value);
        }
    }
}

void wire_extensions_put_unconsumed(wire_reader *reader, wire_extension_list *list, const cJSON *wire,
                                    const char *const *consumed, size_t consumed_count) {
    put_unconsumed_into(reader, &list->unconsumed, wire, consumed, consumed_count);
}

/** A new record of the list's entries, NULL for none. */
static const spisor_value *record_of(wire_reader *reader, const wire_entry_list *list) {
    if (list->count == 0) {
        return NULL;
    }
    spisor_value *record = wire_take(reader, 1, sizeof *record);
    if (record != NULL) {
        record->kind = SPISOR_VALUE_RECORD;
        record->entries = list->entries;
        record->count = list->count;
    }
    return record;
}

const spisor_value *wire_extensions_finish(wire_reader *reader, const wire_extension_list *list) {
    const spisor_value *unconsumed = record_of(reader, &list->unconsumed);
    wire_extension_list notes = *list;
    if (unconsumed != NULL && reader->extra_key != NULL) {
        spisor_entry *entry = entry_for(reader, &notes.notes, reader->extra_key);
        if (entry != NULL) {
            entry->value = *unconsumed;
        }
    }
    return record_of(reader, &notes.notes);
}

const spisor_value *wire_record_of_unconsumed(wire_reader *reader, const cJSON *wire, const char *const *consumed,
                                              size_t consumed_count) {
    wire_entry_list list;
    entries_begin(reader, &list, (size_t)cJSON_GetArraySize(wire));
    put_unconsumed_into(reader, &list, wire, consumed, consumed_count);
    return record_of(reader, &list);
}

void wire_wrap_text(wire_reader *reader, const char *text, const forebay_ir_block **blocks, size_t *count) {
    forebay_ir_block *block = wire_take(reader, 1, sizeof *block);
    *blocks = block;
    *count = block == NULL ? 0 : 1;
    if (block != NULL) {
        block->kind = FOREBAY_IR_BLOCK_TEXT;
        block->text = wire_copy_text(reader, text);
    }
}

#include "wire_writer.h"

#include <string.h>

#include "definition_support.h"
#include "spisor/json_value.h"

static int is_failed(const wire_writer *writer) {
    return writer->status != SPISOR_OK;
}

static void fail(wire_writer *writer, spisor_status status, const char *member) {
    if (!is_failed(writer)) {
        writer->status = status;
        writer->member = member;
    }
}

cJSON *wire_new_object(wire_writer *writer) {
    cJSON *object = is_failed(writer) ? NULL : cJSON_CreateObject();
    if (object == NULL) {
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
    }
    return object;
}

cJSON *wire_new_array(wire_writer *writer) {
    cJSON *array = is_failed(writer) ? NULL : cJSON_CreateArray();
    if (array == NULL) {
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
    }
    return array;
}

void wire_append(wire_writer *writer, cJSON *array, cJSON *item) {
    if (item == NULL) {
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
    } else if (is_failed(writer) || array == NULL || !cJSON_AddItemToArray(array, item)) {
        cJSON_Delete(item);
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
    }
}

void wire_set(wire_writer *writer, cJSON *object, const char *key, cJSON *item) {
    if (item == NULL) {
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
        return;
    }
    int attached = 0;
    if (!is_failed(writer) && object != NULL) {
        attached = cJSON_GetObjectItemCaseSensitive(object, key) != NULL
                       ? cJSON_ReplaceItemInObjectCaseSensitive(object, key, item)
                       : cJSON_AddItemToObject(object, key, item);
    }
    if (!attached) {
        cJSON_Delete(item);
        fail(writer, SPISOR_OUT_OF_MEMORY, NULL);
    }
}

void wire_set_text(wire_writer *writer, cJSON *object, const char *key, const char *text) {
    wire_set(writer, object, key, is_failed(writer) ? NULL : cJSON_CreateString(text));
}

void wire_set_text_or_null(wire_writer *writer, cJSON *object, const char *key, const char *text) {
    if (text == NULL) {
        wire_set(writer, object, key, is_failed(writer) ? NULL : cJSON_CreateNull());
    } else {
        wire_set_text(writer, object, key, text);
    }
}

void wire_set_count(wire_writer *writer, cJSON *object, const char *key, uint64_t count) {
    wire_set_number(writer, object, key, (double)count);
}

void wire_set_number(wire_writer *writer, cJSON *object, const char *key, double number) {
    wire_set(writer, object, key, is_failed(writer) ? NULL : cJSON_CreateNumber(number));
}

void wire_set_flag(wire_writer *writer, cJSON *object, const char *key, uint32_t flag) {
    wire_set(writer, object, key, is_failed(writer) ? NULL : cJSON_CreateBool(flag != 0));
}

cJSON *wire_json_of(wire_writer *writer, const spisor_value *value, const char *member) {
    cJSON *json = NULL;
    if (is_failed(writer)) {
        return NULL;
    }
    spisor_status status = spisor_json_of_value(value, &json);
    if (status != SPISOR_OK) {
        fail(writer, status, member);
    }
    return json;
}

void wire_set_value(wire_writer *writer, cJSON *object, const char *key, const spisor_value *value,
                    const char *member) {
    cJSON *json = wire_json_of(writer, value, member);
    if (json != NULL) {
        wire_set(writer, object, key, json);
    }
}

void wire_set_record(wire_writer *writer, cJSON *object, const spisor_value *record, const char *member) {
    if (wire_value_of_kind(record, SPISOR_VALUE_RECORD) == NULL) {
        return;
    }
    for (size_t index = 0; index < record->count; index++) {
        wire_set_value(writer, object, record->entries[index].key, &record->entries[index].value, member);
    }
}

int wire_value_count(const spisor_value *value, uint64_t *count) {
    if (value == NULL || value->kind != SPISOR_VALUE_NUMBER || !(value->number >= 0) ||
        value->number > FOREBAY_EXACT_LIMIT || (double)(uint64_t)value->number != value->number) {
        return 0;
    }
    *count = (uint64_t)value->number;
    return 1;
}

const spisor_value *wire_value_of_kind(const spisor_value *value, spisor_value_kind kind) {
    return value != NULL && value->kind == (uint32_t)kind ? value : NULL;
}

const spisor_value *wire_extension_of(const spisor_value *extensions, const char *key) {
    return wire_value_of_kind(extensions, SPISOR_VALUE_RECORD) == NULL
               ? NULL
               : spisor_value_member(extensions, key, strlen(key));
}

int wire_extension_flag_is_set(const spisor_value *extensions, const char *key) {
    const spisor_value *flag = wire_value_of_kind(wire_extension_of(extensions, key), SPISOR_VALUE_BOOLEAN);
    return flag != NULL && flag->boolean == 1;
}

static int is_translator_key(const char *key) {
    return key[0] == '$';
}

void wire_set_extensions(wire_writer *writer, cJSON *object, const spisor_value *extensions,
                         const char *own_extra_key) {
    if (wire_value_of_kind(extensions, SPISOR_VALUE_RECORD) == NULL) {
        return;
    }
    for (size_t index = 0; index < extensions->count; index++) {
        const spisor_entry *entry = &extensions->entries[index];
        if (!is_translator_key(entry->key)) {
            wire_set_value(writer, object, entry->key, &entry->value, "extensions");
        }
    }
    if (own_extra_key != NULL) {
        wire_set_record(writer, object, wire_extension_of(extensions, own_extra_key), "extensions");
    }
}

static int is_absent(const spisor_value *value) {
    return value == NULL || value->kind == SPISOR_VALUE_NULL;
}

int wire_is_plain_text(const forebay_ir_block *block) {
    return block->kind == FOREBAY_IR_BLOCK_TEXT && block->cache_control == NULL && is_absent(block->extensions);
}

int wire_is_written_as_string(const spisor_value *extensions, const char *flag, const forebay_ir_block *blocks,
                              size_t count) {
    return wire_extension_flag_is_set(extensions, flag) && count == 1 && wire_is_plain_text(&blocks[0]);
}

#include "store_document.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "spisor/json_write.h"
#include "store_file.h"

static cJSON *empty_document(const store_document_kind *kind) {
    cJSON *document = cJSON_CreateObject();
    if (document == NULL || cJSON_AddNumberToObject(document, "format", kind->format) == NULL ||
        cJSON_AddObjectToObject(document, kind->member) == NULL) {
        cJSON_Delete(document);
        return NULL;
    }
    return document;
}

store_document_status store_document_read(const char *path, const store_document_kind *kind, cJSON **document, int *is_damaged) {
    spisor_json_file_state state = SPISOR_JSON_FILE_UNREADABLE;
    cJSON *read = spisor_read_json_file(path, &state);
    const cJSON *format = cJSON_GetObjectItemCaseSensitive(read, "format");
    if (state == SPISOR_JSON_FILE_OUT_OF_MEMORY) {
        return STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    if (cJSON_IsNumber(format) && format->valuedouble != kind->format) {
        cJSON_Delete(read);
        return STORE_DOCUMENT_UNUSABLE;
    }
    if (!cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(read, kind->member))) {
        *is_damaged = state != SPISOR_JSON_FILE_ABSENT;
        cJSON_Delete(read);
        read = empty_document(kind);
    }
    *document = read;
    return read == NULL ? STORE_DOCUMENT_OUT_OF_MEMORY : STORE_DOCUMENT_READY;
}

static store_document_status status_of(spisor_status status) {
    return status == SPISOR_OK              ? STORE_DOCUMENT_READY
           : status == SPISOR_OUT_OF_MEMORY ? STORE_DOCUMENT_OUT_OF_MEMORY
           : status == SPISOR_NONE          ? STORE_DOCUMENT_LOCKED
                                            : STORE_DOCUMENT_UNUSABLE;
}

store_document_status store_document_open(const char *path, const store_document_kind *kind, spisor_lock **guard, cJSON **document) {
    int is_damaged = 0;
    store_document_status status = status_of(store_file_lock_soon(path, guard));
    return status == STORE_DOCUMENT_READY ? store_document_read(path, kind, document, &is_damaged) : status;
}

store_document_status store_document_write(const char *path, const cJSON *document) {
    char *text = spisor_json_stringify_pretty(document);
    spisor_status status = text == NULL ? SPISOR_OUT_OF_MEMORY : spisor_replace_file(path, (const uint8_t *)text, strlen(text));
    spisor_memory_release(text);
    return status_of(status);
}

const char *store_document_problem(store_document_status status) {
    return status == STORE_DOCUMENT_LOCKED ? "is locked by another program" : "cannot be used";
}

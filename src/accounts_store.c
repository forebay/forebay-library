#include "accounts_store.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "spisor/json_write.h"
#include "store_file.h"

#define FORMAT_MEMBER "format"
#define STORE_FORMAT 1

static accounts_store_status status_of(spisor_status status, accounts_store_status refused) {
    return status == SPISOR_OK ? ACCOUNTS_STORE_READY : status == SPISOR_OUT_OF_MEMORY ? ACCOUNTS_STORE_OUT_OF_MEMORY : refused;
}

static int ensure_array(cJSON *document, const char *name) {
    if (cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(document, name))) {
        return 1;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(document, name);
    return cJSON_AddArrayToObject(document, name) != NULL;
}

static int ensure_number(cJSON *document, const char *name, double fallback) {
    if (cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(document, name))) {
        return 1;
    }
    cJSON_DeleteItemFromObjectCaseSensitive(document, name);
    return cJSON_AddNumberToObject(document, name, fallback) != NULL;
}

static int ensure_lane_cursors(cJSON *document) {
    cJSON *cursors = cJSON_GetObjectItemCaseSensitive(document, "activeIndexByLane");
    if (!cJSON_IsObject(cursors)) {
        cJSON_DeleteItemFromObjectCaseSensitive(document, "activeIndexByLane");
        return cJSON_AddObjectToObject(document, "activeIndexByLane") != NULL;
    }
    cJSON *cursor = cursors->child;
    while (cursor != NULL) {
        cJSON *next = cursor->next;
        if (!cJSON_IsNumber(cursor)) {
            cJSON_DeleteItemFromObjectCaseSensitive(cursors, cursor->string);
        }
        cursor = next;
    }
    return 1;
}

/** Whether this library reads the document's format: the one it writes, or none stated. */
static int is_readable_format(const cJSON *document) {
    const cJSON *format = cJSON_GetObjectItemCaseSensitive(document, FORMAT_MEMBER);
    return format == NULL || (cJSON_IsNumber(format) && format->valuedouble == STORE_FORMAT);
}

static int ensure_format(cJSON *document) {
    return cJSON_GetObjectItemCaseSensitive(document, FORMAT_MEMBER) != NULL ||
           cJSON_AddNumberToObject(document, FORMAT_MEMBER, STORE_FORMAT) != NULL;
}

/** Gives the document its four pool members, leaving every other member as it was. */
static int normalize(cJSON *document) {
    return ensure_format(document) && ensure_array(document, "accounts") &&
           ensure_number(document, "activeIndex", 0) && ensure_lane_cursors(document);
}

static accounts_store_status read_document(const char *path, cJSON **document) {
    spisor_json_file_state state = SPISOR_JSON_FILE_UNREADABLE;
    cJSON *parsed = spisor_read_json_file(path, &state);
    if (state == SPISOR_JSON_FILE_OUT_OF_MEMORY) {
        return ACCOUNTS_STORE_OUT_OF_MEMORY;
    }
    if (state == SPISOR_JSON_FILE_ABSENT) {
        *document = cJSON_CreateObject();
        return *document == NULL ? ACCOUNTS_STORE_OUT_OF_MEMORY : ACCOUNTS_STORE_READY;
    }
    if (state != SPISOR_JSON_FILE_PARSED || !cJSON_IsObject(parsed)) {
        cJSON_Delete(parsed);
        return ACCOUNTS_STORE_UNREADABLE;
    }
    if (!is_readable_format(parsed)) {
        cJSON_Delete(parsed);
        return ACCOUNTS_STORE_OTHER_FORMAT;
    }
    *document = parsed;
    return ACCOUNTS_STORE_READY;
}

static accounts_store_status load(accounts_store *store) {
    accounts_store_status status = read_document(store->path, &store->document);
    if (status == ACCOUNTS_STORE_READY && !normalize(store->document)) {
        status = ACCOUNTS_STORE_OUT_OF_MEMORY;
    }
    return status;
}

accounts_store_status accounts_store_open(const char *path, int locked, accounts_store *store) {
    memset(store, 0, sizeof(*store));
    store->path = spisor_memory_duplicate_text(path);
    accounts_store_status status = store->path == NULL ? ACCOUNTS_STORE_OUT_OF_MEMORY : ACCOUNTS_STORE_READY;
    if (status == ACCOUNTS_STORE_READY && locked) {
        status = status_of(store_file_lock(store->path, &store->guard), ACCOUNTS_STORE_UNLOCKABLE);
    }
    if (status == ACCOUNTS_STORE_READY) {
        status = load(store);
    }
    if (status != ACCOUNTS_STORE_READY) {
        accounts_store_close(store);
    }
    return status;
}

accounts_store_status accounts_store_save(const accounts_store *store) {
    char *text = spisor_json_stringify_pretty(store->document);
    if (text == NULL) {
        return ACCOUNTS_STORE_OUT_OF_MEMORY;
    }
    accounts_store_status status = status_of(store_file_make_folder(store->path), ACCOUNTS_STORE_UNWRITABLE);
    if (status == ACCOUNTS_STORE_READY) {
        status = status_of(spisor_replace_file(store->path, (const uint8_t *)text, strlen(text)), ACCOUNTS_STORE_UNWRITABLE);
    }
    spisor_memory_release(text);
    return status;
}

void accounts_store_close(accounts_store *store) {
    spisor_unlock(store->guard);
    cJSON_Delete(store->document);
    spisor_memory_release(store->path);
    memset(store, 0, sizeof(*store));
}

cJSON *accounts_store_accounts(const accounts_store *store) {
    return cJSON_GetObjectItemCaseSensitive(store->document, "accounts");
}

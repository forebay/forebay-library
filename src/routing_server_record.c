#include "routing_server_record.h"

#include "service_support.h"

static const store_document_kind SERVED = {1, "served"};

static cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

cJSON *routing_server_json(const char *provider, const char *plugin) {
    cJSON *server = cJSON_CreateObject();
    if (server == NULL || cJSON_AddStringToObject(server, "provider", provider) == NULL ||
        (plugin != NULL && cJSON_AddStringToObject(server, "plugin", plugin) == NULL)) {
        cJSON_Delete(server);
        return NULL;
    }
    return server;
}

const cJSON *routing_server_of(const cJSON *served, const char *model) {
    const cJSON *server = member_of(served, model);
    const cJSON *plugin = member_of(server, "plugin");
    return cJSON_IsString(member_of(server, "provider")) && (plugin == NULL || cJSON_IsString(plugin)) ? server : NULL;
}

static int says_all(const cJSON *document, const cJSON *learned) {
    const cJSON *server = NULL;
    cJSON_ArrayForEach(server, learned) {
        if (!cJSON_Compare(member_of(member_of(document, "served"), server->string), server, 1)) {
            return 0;
        }
    }
    return 1;
}

/** Puts each of `learned` in the place of what `served` says of its model; 0 when memory runs out. */
static int put_all(cJSON *served, const cJSON *learned) {
    const cJSON *server = NULL;
    cJSON_ArrayForEach(server, learned) {
        cJSON_DeleteItemFromObjectCaseSensitive(served, server->string);
        if (!service_add(served, server->string, cJSON_Duplicate(server, 1))) {
            return 0;
        }
    }
    return 1;
}

/** Writes what was learned under the file's lock, *document then being the one written. */
static store_document_status write_learned(const char *path, const cJSON *learned, cJSON **document) {
    spisor_lock *guard = NULL;
    cJSON *changed = NULL;
    store_document_status status = store_document_open(path, &SERVED, &guard, &changed);
    if (status == STORE_DOCUMENT_READY) {
        status = put_all(member_of(changed, "served"), learned) ? store_document_write(path, changed) : STORE_DOCUMENT_OUT_OF_MEMORY;
        cJSON_Delete(*document);
        *document = changed;
    }
    spisor_unlock(guard);
    return status;
}

/** @implNote What the file says is first read without its lock, which a file replaced as a whole does not need. */
store_document_status routing_server_keep(const char *path, const cJSON *learned, cJSON **served) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_status status = store_document_read(path, &SERVED, &document, &is_damaged);
    if (status == STORE_DOCUMENT_READY && !says_all(document, learned)) {
        status = write_learned(path, learned, &document);
    } else if (status == STORE_DOCUMENT_READY && is_damaged) {
        status = STORE_DOCUMENT_UNUSABLE;
        cJSON_Delete(document);
        document = NULL;
    }
    *served = cJSON_DetachItemFromObjectCaseSensitive(document, "served");
    cJSON_Delete(document);
    return status;
}

#include "routing_server_record.h"

#include <string.h>

#include "service_support.h"

static const store_document_kind SERVED = {1, "served"};

static cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

static int is_server(const cJSON *entry) {
    const cJSON *plugin = member_of(entry, "plugin");
    return cJSON_IsString(member_of(entry, "provider")) && (plugin == NULL || cJSON_IsString(plugin));
}

store_document_status routing_server_read(const char *path, const char *model, cJSON **server) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_status status = store_document_read(path, &SERVED, &document, &is_damaged);
    cJSON *served = member_of(document, "served");
    if (is_server(member_of(served, model))) {
        *server = cJSON_DetachItemFromObjectCaseSensitive(served, model);
    }
    cJSON_Delete(document);
    return is_damaged && status == STORE_DOCUMENT_READY ? STORE_DOCUMENT_UNUSABLE : status;
}

static int is_same_text(const cJSON *entry, const char *name, const char *text) {
    const char *held = cJSON_GetStringValue(member_of(entry, name));
    return held == NULL || text == NULL ? held == text : strcmp(held, text) == 0;
}

static cJSON *server_json(const char *provider, const char *plugin) {
    cJSON *server = cJSON_CreateObject();
    if (server == NULL || cJSON_AddStringToObject(server, "provider", provider) == NULL ||
        (plugin != NULL && cJSON_AddStringToObject(server, "plugin", plugin) == NULL)) {
        cJSON_Delete(server);
        return NULL;
    }
    return server;
}

static int says_so(const cJSON *document, const char *model, const char *provider, const char *plugin) {
    const cJSON *held = member_of(member_of(document, "served"), model);
    return is_server(held) && is_same_text(held, "provider", provider) && is_same_text(held, "plugin", plugin);
}

static store_document_status write_server(const char *path, cJSON *document, const char *model, const char *provider, const char *plugin) {
    cJSON *served = member_of(document, "served");
    cJSON_DeleteItemFromObjectCaseSensitive(served, model);
    return service_add(served, model, server_json(provider, plugin)) ? store_document_write(path, document) : STORE_DOCUMENT_OUT_OF_MEMORY;
}

/** Whether the file says so as it stands, which no lock is needed for, since a file is replaced as a whole. */
static store_document_status read_whether_kept(const char *path, const char *model, const char *provider, const char *plugin, int *is_kept) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_status status = store_document_read(path, &SERVED, &document, &is_damaged);
    *is_kept = says_so(document, model, provider, plugin);
    cJSON_Delete(document);
    return status;
}

store_document_status routing_server_keep(const char *path, const char *model, const char *provider, const char *plugin) {
    spisor_lock *guard = NULL;
    cJSON *document = NULL;
    int is_kept = 0;
    store_document_status status = read_whether_kept(path, model, provider, plugin, &is_kept);
    if (status != STORE_DOCUMENT_READY || is_kept) {
        return status;
    }
    status = store_document_open(path, &SERVED, &guard, &document);
    if (status == STORE_DOCUMENT_READY) {
        status = write_server(path, document, model, provider, plugin);
    }
    cJSON_Delete(document);
    spisor_unlock(guard);
    return status;
}

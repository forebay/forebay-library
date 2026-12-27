#include "routing_server_record.h"

#include <string.h>

#include "service_support.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "spisor/json_write.h"
#include "store_file.h"

#define FORMAT 1

static cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

static int is_server(const cJSON *entry) {
    const cJSON *plugin = member_of(entry, "plugin");
    return cJSON_IsString(member_of(entry, "provider")) && (plugin == NULL || cJSON_IsString(plugin));
}

static cJSON *empty_document(void) {
    cJSON *document = cJSON_CreateObject();
    if (document == NULL || cJSON_AddNumberToObject(document, "format", FORMAT) == NULL ||
        cJSON_AddObjectToObject(document, "served") == NULL) {
        cJSON_Delete(document);
        return NULL;
    }
    return document;
}

/** The file's document, or an empty one, *is_damaged telling whether there is a file, which is unreadable or cut short. */
static routing_server_status read_document(const char *path, cJSON **document, int *is_damaged) {
    spisor_json_file_state state = SPISOR_JSON_FILE_UNREADABLE;
    cJSON *read = spisor_read_json_file(path, &state);
    const cJSON *format = member_of(read, "format");
    if (state == SPISOR_JSON_FILE_OUT_OF_MEMORY) {
        return ROUTING_SERVER_OUT_OF_MEMORY;
    }
    if (cJSON_IsNumber(format) && format->valuedouble != FORMAT) {
        cJSON_Delete(read);
        return ROUTING_SERVER_UNUSABLE;
    }
    if (!cJSON_IsObject(member_of(read, "served"))) {
        *is_damaged = state != SPISOR_JSON_FILE_ABSENT;
        cJSON_Delete(read);
        read = empty_document();
    }
    *document = read;
    return read == NULL ? ROUTING_SERVER_OUT_OF_MEMORY : ROUTING_SERVER_READY;
}

routing_server_status routing_server_read(const char *path, const char *model, cJSON **server) {
    cJSON *document = NULL;
    int is_damaged = 0;
    routing_server_status status = read_document(path, &document, &is_damaged);
    cJSON *served = member_of(document, "served");
    if (is_server(member_of(served, model))) {
        *server = cJSON_DetachItemFromObjectCaseSensitive(served, model);
    }
    cJSON_Delete(document);
    return is_damaged && status == ROUTING_SERVER_READY ? ROUTING_SERVER_UNUSABLE : status;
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

static routing_server_status status_of(spisor_status status) {
    return status == SPISOR_OK              ? ROUTING_SERVER_READY
           : status == SPISOR_OUT_OF_MEMORY ? ROUTING_SERVER_OUT_OF_MEMORY
           : status == SPISOR_NONE          ? ROUTING_SERVER_LOCKED
                                            : ROUTING_SERVER_UNUSABLE;
}

static routing_server_status write_document(const char *path, const cJSON *document) {
    char *text = spisor_json_stringify_pretty(document);
    spisor_status status = text == NULL ? SPISOR_OUT_OF_MEMORY : spisor_replace_file(path, (const uint8_t *)text, strlen(text));
    spisor_memory_release(text);
    return status_of(status);
}

static int says_so(const cJSON *document, const char *model, const char *provider, const char *plugin) {
    const cJSON *held = member_of(member_of(document, "served"), model);
    return is_server(held) && is_same_text(held, "provider", provider) && is_same_text(held, "plugin", plugin);
}

static routing_server_status write_server(const char *path, cJSON *document, const char *model, const char *provider, const char *plugin) {
    cJSON *served = member_of(document, "served");
    cJSON_DeleteItemFromObjectCaseSensitive(served, model);
    return service_add(served, model, server_json(provider, plugin)) ? write_document(path, document) : ROUTING_SERVER_OUT_OF_MEMORY;
}

/** Whether the file says so as it stands, which no lock is needed for, since a file is replaced as a whole. */
static routing_server_status read_whether_kept(const char *path, const char *model, const char *provider, const char *plugin, int *is_kept) {
    cJSON *document = NULL;
    int is_damaged = 0;
    routing_server_status status = read_document(path, &document, &is_damaged);
    *is_kept = says_so(document, model, provider, plugin);
    cJSON_Delete(document);
    return status;
}

routing_server_status routing_server_keep(const char *path, const char *model, const char *provider, const char *plugin) {
    spisor_lock *guard = NULL;
    cJSON *document = NULL;
    int is_damaged = 0;
    int is_kept = 0;
    routing_server_status status = read_whether_kept(path, model, provider, plugin, &is_kept);
    if (status != ROUTING_SERVER_READY || is_kept) {
        return status;
    }
    status = status_of(store_file_lock_soon(path, &guard));
    if (status == ROUTING_SERVER_READY) {
        status = read_document(path, &document, &is_damaged);
    }
    if (status == ROUTING_SERVER_READY) {
        status = write_server(path, document, model, provider, plugin);
    }
    cJSON_Delete(document);
    spisor_unlock(guard);
    return status;
}

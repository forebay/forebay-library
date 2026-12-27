#include "routing_server_record.h"

#include "definition_support.h"
#include "service_support.h"

#define RENEWED_AFTER_MILLISECONDS 60000.0
#define CLOCK_SET_BACK_MILLISECONDS 600000.0

static const store_document_kind SERVED = {1, "served"};

static cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

cJSON *routing_server_json(const forebay_server *learned) {
    cJSON *server = cJSON_CreateObject();
    if (server == NULL || cJSON_AddStringToObject(server, "provider", learned->provider) == NULL ||
        (learned->plugin != NULL && cJSON_AddStringToObject(server, "plugin", learned->plugin) == NULL) ||
        cJSON_AddNumberToObject(server, "at", learned->at) == NULL ||
        (learned->is_unread && cJSON_AddTrueToObject(server, "isUnread") == NULL)) {
        cJSON_Delete(server);
        return NULL;
    }
    return server;
}

int routing_server_is_unread(const cJSON *server) {
    return cJSON_IsTrue(member_of(server, "isUnread"));
}

const cJSON *routing_server_of(const cJSON *served, const char *model) {
    const cJSON *server = member_of(served, model);
    const cJSON *plugin = member_of(server, "plugin");
    const cJSON *at = member_of(server, "at");
    int is_whole = cJSON_IsString(member_of(server, "provider")) && (plugin == NULL || cJSON_IsString(plugin)) &&
                   cJSON_IsNumber(at) && forebay_is_finite(at->valuedouble);
    return is_whole ? server : NULL;
}

/** When it answered, no later than `now`. */
static double time_of(const cJSON *server, double now) {
    double at = member_of(server, "at")->valuedouble;
    return at < now ? at : now;
}

static int is_same_provider(const cJSON *held, const cJSON *learned) {
    const cJSON *plugin = member_of(held, "plugin");
    return cJSON_Compare(member_of(held, "provider"), member_of(learned, "provider"), 1) &&
           (plugin == NULL ? member_of(learned, "plugin") == NULL : cJSON_Compare(plugin, member_of(learned, "plugin"), 1));
}

/** Whether what the file holds is to stay in the place of what was learned. */
static int is_settled(const cJSON *held, const cJSON *learned, double now) {
    if (held == NULL) {
        return 0;
    }
    int is_time_known = member_of(held, "at")->valuedouble - now <= CLOCK_SET_BACK_MILLISECONDS;
    double lead = time_of(learned, now) - member_of(held, "at")->valuedouble;
    if (is_same_provider(held, learned)) {
        return is_time_known && lead < RENEWED_AFTER_MILLISECONDS;
    }
    return routing_server_is_unread(learned) || (is_time_known && lead < 0);
}

static void drop_settled(cJSON *learned, const cJSON *served, double now) {
    cJSON *server = learned->child;
    while (server != NULL) {
        cJSON *next = server->next;
        if (is_settled(routing_server_of(served, server->string), server, now)) {
            cJSON_Delete(cJSON_DetachItemViaPointer(learned, server));
        }
        server = next;
    }
}

static cJSON *written_json(const cJSON *learned, double now) {
    const forebay_server server = {NULL, cJSON_GetStringValue(member_of(learned, "provider")),
                                   cJSON_GetStringValue(member_of(learned, "plugin")), time_of(learned, now), 0};
    return routing_server_json(&server);
}

/** Puts each of `learned` in the place of what `served` says of its model; 0 when memory runs out. */
static int put_all(cJSON *served, const cJSON *learned, double now) {
    const cJSON *server = NULL;
    cJSON_ArrayForEach(server, learned) {
        cJSON_DeleteItemFromObjectCaseSensitive(served, server->string);
        if (!service_add(served, server->string, written_json(server, now))) {
            return 0;
        }
    }
    return 1;
}

static void drop_all(cJSON *learned) {
    cJSON_Delete(learned->child);
    learned->child = NULL;
}

/** Writes what is not settled by the document of a file whose lock is held. */
static store_document_status write_into(const char *path, double now, cJSON *learned, cJSON *document) {
    cJSON *served = member_of(document, "served");
    drop_settled(learned, served, now);
    if (learned->child == NULL) {
        return STORE_DOCUMENT_READY;
    }
    if (!put_all(served, learned, now)) {
        return STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    store_document_status status = store_document_write(path, document);
    if (status == STORE_DOCUMENT_READY) {
        drop_all(learned);
    }
    return status;
}

/** Writes what was learned under the file's lock, *document then being the one written. */
static store_document_status write_learned(const char *path, double now, cJSON *learned, cJSON **document) {
    spisor_lock *guard = NULL;
    cJSON *changed = NULL;
    store_document_status status = store_document_open(path, &SERVED, &guard, &changed);
    if (status == STORE_DOCUMENT_READY) {
        status = write_into(path, now, learned, changed);
        cJSON_Delete(*document);
        *document = changed;
    }
    spisor_unlock(guard);
    return status;
}

/** @implNote What the file says is first read without its lock, which a file replaced as a whole does not need. */
store_document_status routing_server_keep(const char *path, double now, cJSON *learned, cJSON **served) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_status status = store_document_read(path, &SERVED, &document, &is_damaged);
    if (status == STORE_DOCUMENT_READY) {
        drop_settled(learned, member_of(document, "served"), now);
    }
    if (status == STORE_DOCUMENT_READY && learned->child != NULL) {
        status = write_learned(path, now, learned, &document);
    } else if (status == STORE_DOCUMENT_READY && is_damaged) {
        status = STORE_DOCUMENT_UNUSABLE;
        cJSON_Delete(document);
        document = NULL;
    }
    *served = cJSON_DetachItemFromObjectCaseSensitive(document, "served");
    cJSON_Delete(document);
    return status;
}

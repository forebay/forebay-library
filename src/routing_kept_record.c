#include "routing_kept_record.h"

#include <string.h>

#include "ascii_case.h"
#include "definition_support.h"
#include "service_support.h"

#define RENEWED_AFTER_MILLISECONDS 60000.0
#define CLOCK_SET_BACK_MILLISECONDS 600000.0

static const store_document_kind KEPT = {1, "headers"};

static cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

cJSON *routing_kept_record_entries(const cJSON *document) {
    return member_of(document, KEPT.member);
}

const char *routing_kept_record_value(const cJSON *entry, double *at) {
    const cJSON *time = member_of(entry, "at");
    if (!cJSON_IsNumber(time) || !forebay_is_finite(time->valuedouble)) {
        return NULL;
    }
    *at = time->valuedouble;
    return cJSON_GetStringValue(member_of(entry, "value"));
}

/** The value the reply carries under a name, NULL for none. */
static const char *carried(const forebay_keep_headers_argument *reply, const char *name) {
    for (size_t index = 0; index < reply->header_count; index++) {
        if (ascii_equals_ignoring_case(reply->headers[index].name, name)) {
            return reply->headers[index].value;
        }
    }
    return NULL;
}

static int carries_any(const forebay_keep_headers_argument *reply) {
    for (size_t index = 0; index < reply->name_count; index++) {
        if (carried(reply, reply->names[index]) != NULL) {
            return 1;
        }
    }
    return 0;
}

static int is_named(const forebay_keep_headers_argument *reply, const char *name) {
    for (size_t index = 0; index < reply->name_count; index++) {
        if (strcmp(reply->names[index], name) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether what was kept at `at` came after `now`, and is not only told so by a clock that was set back since. */
static int is_newer(double at, double now) {
    return at > now && at - now <= CLOCK_SET_BACK_MILLISECONDS;
}

/** Whether the entry holds that value and its time still stands for `now`. */
static int says_so(const cJSON *entry, const char *value, double now) {
    double at = 0;
    const char *held = routing_kept_record_value(entry, &at);
    return held != NULL && value != NULL && strcmp(held, value) == 0 && at <= now && now - at < RENEWED_AFTER_MILLISECONDS;
}

static int holds_newer(const cJSON *document, double now) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, routing_kept_record_entries(document)) {
        double at = 0;
        if (routing_kept_record_value(entry, &at) != NULL && is_newer(at, now)) {
            return 1;
        }
    }
    return 0;
}

/** Whether the document holds what the reply carries and nothing else. */
static int says_the_same(const cJSON *document, const forebay_keep_headers_argument *reply) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, routing_kept_record_entries(document)) {
        if (!is_named(reply, entry->string) || !says_so(entry, carried(reply, entry->string), reply->now)) {
            return 0;
        }
    }
    for (size_t index = 0; index < reply->name_count; index++) {
        const char *name = reply->names[index];
        if (carried(reply, name) != NULL && member_of(routing_kept_record_entries(document), name) == NULL) {
            return 0;
        }
    }
    return 1;
}

/** Puts an item in the place of the one of its name, or at the end, consuming it; 0 for no item and when memory runs out. */
static int put(cJSON *object, const char *name, cJSON *item) {
    if (item == NULL || member_of(object, name) == NULL) {
        return service_add(object, name, item);
    }
    if (!cJSON_ReplaceItemInObjectCaseSensitive(object, name, item)) {
        cJSON_Delete(item);
        return 0;
    }
    return 1;
}

static int begin_for(cJSON *document, const forebay_keep_headers_argument *reply) {
    return put(document, "door", cJSON_CreateString(reply->door)) && put(document, "login", cJSON_CreateNumber(reply->login)) &&
           put(document, KEPT.member, cJSON_CreateObject());
}

static cJSON *entry_of(const char *value, double at) {
    cJSON *entry = cJSON_CreateObject();
    if (entry == NULL || cJSON_AddStringToObject(entry, "value", value) == NULL || cJSON_AddNumberToObject(entry, "at", at) == NULL) {
        cJSON_Delete(entry);
        return NULL;
    }
    return entry;
}

static void drop_unnamed(cJSON *entries, const forebay_keep_headers_argument *reply, int *is_changed) {
    cJSON *entry = entries->child;
    while (entry != NULL) {
        cJSON *next = entry->next;
        if (!is_named(reply, entry->string)) {
            cJSON_Delete(cJSON_DetachItemViaPointer(entries, entry));
            *is_changed = 1;
        }
        entry = next;
    }
}

static int put_carried(cJSON *entries, const forebay_keep_headers_argument *reply, int *is_changed) {
    for (size_t index = 0; index < reply->name_count; index++) {
        const char *name = reply->names[index];
        const char *value = carried(reply, name);
        const cJSON *held = member_of(entries, name);
        double at = 0;
        int is_older = routing_kept_record_value(held, &at) != NULL && is_newer(at, reply->now);
        if (value == NULL || is_older || says_so(held, value, reply->now)) {
            continue;
        }
        if (!put(entries, name, entry_of(value, reply->now))) {
            return 0;
        }
        *is_changed = 1;
    }
    return 1;
}

/** Whose figures the document holds, as the reply sees it. */
typedef enum figures_owner {
    OWNER_THIS_LOGIN,
    OWNER_LOGIN_BEFORE,
    OWNER_LOGIN_SINCE,
    /** Another door's, which may be on the same login or not. */
    OWNER_UNKNOWN
} figures_owner;

static figures_owner owner_of(const cJSON *document, const forebay_keep_headers_argument *reply) {
    const char *door = cJSON_GetStringValue(member_of(document, "door"));
    const cJSON *login = member_of(document, "login");
    if (door == NULL || !cJSON_IsNumber(login) || strcmp(door, reply->door) != 0) {
        return OWNER_UNKNOWN;
    }
    return login->valuedouble == reply->login  ? OWNER_THIS_LOGIN
           : login->valuedouble < reply->login ? OWNER_LOGIN_BEFORE
                                               : OWNER_LOGIN_SINCE;
}

/** Whether the reply, which carries no figure, tells that the login in use now has none. */
static int ends_figures(const cJSON *document, const forebay_keep_headers_argument *reply) {
    return owner_of(document, reply) == OWNER_LOGIN_BEFORE && reply->status >= 200 && reply->status < 300 &&
           routing_kept_record_entries(document)->child != NULL;
}

/** Whether the reply is to leave the document as it is, whatever it carries. */
static int is_passed_over(const cJSON *document, const forebay_keep_headers_argument *reply) {
    figures_owner owner = owner_of(document, reply);
    return owner == OWNER_LOGIN_SINCE ||
           (owner == OWNER_UNKNOWN && (holds_newer(document, reply->now) || says_the_same(document, reply)));
}

/** Takes what the reply tells into the document; 0 when memory runs out, the document then being of no use. */
static int take(cJSON *document, const forebay_keep_headers_argument *reply, int *is_changed) {
    *is_changed = 0;
    if (!carries_any(reply)) {
        *is_changed = ends_figures(document, reply);
        return !*is_changed || begin_for(document, reply);
    }
    if (is_passed_over(document, reply)) {
        return 1;
    }
    if (owner_of(document, reply) != OWNER_THIS_LOGIN) {
        *is_changed = 1;
        if (!begin_for(document, reply)) {
            return 0;
        }
    }
    drop_unnamed(routing_kept_record_entries(document), reply, is_changed);
    return put_carried(routing_kept_record_entries(document), reply, is_changed);
}

/** Whether the file, as it stands, is to be written for the reply, which no lock is needed for, since it is replaced as a whole. */
static store_document_status read_whether_changed(const forebay_keep_headers_argument *reply, int *is_changed) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_status status = store_document_read(reply->record_file, &KEPT, &document, &is_damaged);
    if (status == STORE_DOCUMENT_READY && !take(document, reply, is_changed)) {
        status = STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    cJSON_Delete(document);
    return status;
}

store_document_status routing_kept_record_keep(const forebay_keep_headers_argument *reply) {
    spisor_lock *guard = NULL;
    cJSON *document = NULL;
    int is_changed = 0;
    store_document_status status = read_whether_changed(reply, &is_changed);
    if (status != STORE_DOCUMENT_READY || !is_changed) {
        return status;
    }
    status = store_document_open(reply->record_file, &KEPT, &guard, &document);
    if (status == STORE_DOCUMENT_READY && !take(document, reply, &is_changed)) {
        status = STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    if (status == STORE_DOCUMENT_READY && is_changed) {
        status = store_document_write(reply->record_file, document);
    }
    cJSON_Delete(document);
    spisor_unlock(guard);
    return status;
}

store_document_status routing_kept_record_read(const char *path, cJSON **document) {
    int is_damaged = 0;
    store_document_status status = store_document_read(path, &KEPT, document, &is_damaged);
    return status == STORE_DOCUMENT_READY && is_damaged ? STORE_DOCUMENT_UNUSABLE : status;
}

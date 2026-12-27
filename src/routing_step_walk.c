#include "routing_step_walk.h"

#include "spisor/allocation.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "model_id.h"

/** @implNote A sentence begins with a provider's id as it is, so this one, which may begin it too, has no article. */
#define OWN_LOGIN "your own login"

int routing_walk_start(step_walk *walk) {
    walk->account_index = -1;
    walk->log = cJSON_CreateArray();
    walk->notices = cJSON_CreateArray();
    walk->asked = cJSON_CreateArray();
    return walk->log != NULL && walk->notices != NULL && walk->asked != NULL;
}

int routing_walk_log(step_walk *walk, const char *level, const char *format, ...) {
    va_list values;
    va_start(values, format);
    char *message = routing_formatted_list(format, values);
    va_end(values);
    cJSON *line = cJSON_CreateObject();
    int added = message != NULL && line != NULL && cJSON_AddStringToObject(line, "level", level) != NULL &&
                cJSON_AddStringToObject(line, "message", message) != NULL;
    spisor_memory_release(message);
    if (!added) {
        cJSON_Delete(line);
        return 0;
    }
    return service_push(walk->log, line);
}

int routing_walk_notice(step_walk *walk, const char *kind, const char *format, ...) {
    va_list values;
    va_start(values, format);
    char *formatted = routing_formatted_list(format, values);
    char *text = formatted == NULL ? NULL : routing_on_one_line(formatted);
    va_end(values);
    spisor_memory_release(formatted);
    cJSON *notice = cJSON_CreateObject();
    int added = text != NULL && notice != NULL && cJSON_AddStringToObject(notice, "kind", kind) != NULL &&
                cJSON_AddStringToObject(notice, "model", walk->requested) != NULL &&
                cJSON_AddStringToObject(notice, "text", text) != NULL;
    spisor_memory_release(text);
    if (!added) {
        cJSON_Delete(notice);
        return 0;
    }
    return service_push(walk->notices, notice);
}

int routing_walk_remember_failure(step_walk *walk, char *message) {
    spisor_memory_release(walk->failure);
    walk->failure = message;
    return message != NULL;
}

int routing_walk_remember_unasked(step_walk *walk, const char *reason) {
    int follows = walk->has_failed && walk->failure != NULL;
    return routing_walk_remember_failure(walk, routing_formatted("%s%s%s", follows ? walk->failure : "", follows ? "; " : "", reason));
}

static void keep_the_first_to_end(const cJSON **kept_headers, double *kept_reset_at, const cJSON *headers, double reset_at) {
    int is_known = *kept_headers != NULL && *kept_reset_at > 0;
    if (!is_known || (reset_at > 0 && reset_at < *kept_reset_at)) {
        *kept_headers = headers;
        *kept_reset_at = reset_at;
    }
}

void routing_walk_remember_limit(step_walk *walk, const cJSON *headers, double reset_at) {
    keep_the_first_to_end(&walk->limited_headers, &walk->limited_reset_at, headers, reset_at);
}

void routing_walk_remember_entry_limit(step_walk *walk, const cJSON *headers, double reset_at) {
    keep_the_first_to_end(&walk->entry_limited_headers, &walk->entry_limited_reset_at, headers, reset_at);
}

void routing_walk_discard(step_walk *walk) {
    spisor_memory_release(walk->failure);
    cJSON_Delete(walk->log);
    cJSON_Delete(walk->notices);
    cJSON_Delete(walk->asked);
}

const char *routing_walk_asked_for(const step_walk *walk) {
    return walk->requested == NULL || walk->requested[0] == '\0' ? "the request" : walk->requested;
}

int routing_walk_is_own(const step_walk *walk, int index) {
    return routing_is_own_login(cJSON_GetArrayItem(walk->chain, index));
}

static const char *member_of_entry(const step_walk *walk, int index, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(walk->chain, index), name)->valuestring;
}

const char *routing_walk_provider(const step_walk *walk, int index) {
    return routing_walk_is_own(walk, index) ? OWN_LOGIN : member_of_entry(walk, index, "provider");
}

const char *routing_walk_model(const step_walk *walk, int index) {
    return routing_walk_is_own(walk, index) ? walk->requested : member_of_entry(walk, index, "model");
}

int routing_walk_is_asked_for(const step_walk *walk, int index) {
    const forebay_model_source source = {routing_walk_provider(walk, index), routing_walk_model(walk, index)};
    return model_id_means(walk->requested, &source);
}

static int does_run(const step_walk *walk, const cJSON *providers, int index) {
    return !routing_walk_is_own(walk, index) && routing_is_listed(providers, routing_walk_provider(walk, index));
}

static int does_list(const step_walk *walk, int index) {
    const cJSON *offered = cJSON_GetObjectItemCaseSensitive(walk->models, routing_walk_provider(walk, index));
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(offered, "models"), routing_walk_model(walk, index)) != NULL;
}

int routing_walk_is_offered(const step_walk *walk, const cJSON *providers, int index) {
    return does_run(walk, providers, index) && does_list(walk, index);
}

int routing_walk_is_unlisted(const step_walk *walk, const cJSON *providers, int index) {
    return does_run(walk, providers, index) && !does_list(walk, index);
}

char *routing_walk_target(const step_walk *walk, int index) {
    return routing_walk_is_own(walk, index)
               ? routing_formatted("%s", OWN_LOGIN)
               : routing_formatted("%s's %s", routing_walk_provider(walk, index), routing_walk_model(walk, index));
}

static int is_same_member(const cJSON *entry, const cJSON *other, const char *name) {
    return strcmp(cJSON_GetObjectItemCaseSensitive(entry, name)->valuestring,
                  cJSON_GetObjectItemCaseSensitive(other, name)->valuestring) == 0;
}

int routing_walk_is_same_target(const cJSON *entry, const cJSON *other) {
    if (routing_is_own_login(entry) || routing_is_own_login(other)) {
        return routing_is_own_login(entry) && routing_is_own_login(other);
    }
    return is_same_member(entry, other, "provider") && is_same_member(entry, other, "model");
}

int routing_walk_was_asked(const step_walk *walk, int index) {
    const cJSON *entry = cJSON_GetArrayItem(walk->chain, index);
    const cJSON *asked = NULL;
    cJSON_ArrayForEach(asked, walk->asked) {
        if (routing_walk_is_same_target(asked, entry)) {
            return 1;
        }
    }
    return 0;
}

int routing_walk_note_asked(step_walk *walk, int index) {
    return service_push(walk->asked, cJSON_Duplicate(cJSON_GetArrayItem(walk->chain, index), 1));
}

static int read_asked(const cJSON *json, step_walk *walk) {
    const cJSON *asked = NULL;
    cJSON_ArrayForEach(asked, cJSON_GetObjectItemCaseSensitive(json, "asked")) {
        if (!service_push(walk->asked, cJSON_Duplicate(asked, 1))) {
            return 0;
        }
    }
    return 1;
}

/** A limit the walk's JSON holds, NULL for none. */
static void read_limited(const cJSON *limited, const cJSON **headers, double *reset_at) {
    const cJSON *at = cJSON_GetObjectItemCaseSensitive(limited, "resetAt");
    *headers = cJSON_GetObjectItemCaseSensitive(limited, "headers");
    *reset_at = at == NULL ? 0 : at->valuedouble;
}

int routing_walk_read(const cJSON *json, step_walk *walk) {
    const cJSON *failure = cJSON_GetObjectItemCaseSensitive(json, "failure");
    read_limited(cJSON_GetObjectItemCaseSensitive(json, "limited"), &walk->limited_headers, &walk->limited_reset_at);
    read_limited(cJSON_GetObjectItemCaseSensitive(json, "entryLimited"), &walk->entry_limited_headers,
                 &walk->entry_limited_reset_at);
    walk->requested = cJSON_GetObjectItemCaseSensitive(json, "requested")->valuestring;
    walk->chain = cJSON_GetObjectItemCaseSensitive(json, "chain");
    walk->index = (int)cJSON_GetObjectItemCaseSensitive(json, "index")->valuedouble;
    walk->served_before = cJSON_GetObjectItemCaseSensitive(json, "servedBefore");
    walk->is_record_unread = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isRecordUnread"));
    walk->is_plain = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isPlain"));
    walk->is_server_kept = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isServerKept"));
    walk->is_own_model = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isOwnModel"));
    walk->is_count = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isCount"));
    walk->is_refreshed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isRefreshed"));
    walk->interface_command = cJSON_GetObjectItemCaseSensitive(json, "interfaceCommand")->valuestring;
    walk->has_waited = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "hasWaited"));
    walk->picked_account = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "pickedAccount"));
    walk->accounts = cJSON_GetObjectItemCaseSensitive(json, "accounts");
    walk->account_index = (int)cJSON_GetObjectItemCaseSensitive(json, "accountIndex")->valuedouble;
    walk->failed = cJSON_GetObjectItemCaseSensitive(json, "failed");
    walk->is_slot_name = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isSlotName"));
    walk->lacks_login = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "lacksLogin"));
    walk->has_failed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "hasFailed"));
    walk->gone = cJSON_GetObjectItemCaseSensitive(json, "gone");
    if (!read_asked(json, walk)) {
        return 0;
    }
    return failure == NULL || routing_walk_remember_failure(walk, routing_formatted("%s", failure->valuestring));
}

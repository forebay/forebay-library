#include "routing_step_walk.h"

#include "spisor/allocation.h"

#include <stdarg.h>
#include <stdlib.h>

/** @implNote A sentence begins with a provider's id as it is, so this one, which may begin it too, has no article. */
#define OWN_LOGIN "your own login"

int routing_walk_start(step_walk *walk) {
    walk->log = cJSON_CreateArray();
    walk->notices = cJSON_CreateArray();
    return walk->log != NULL && walk->notices != NULL;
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
    char *text = routing_formatted_list(format, values);
    va_end(values);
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

void routing_walk_remember_limit(step_walk *walk, const cJSON *headers, double reset_at) {
    int is_known = walk->limited_headers != NULL && walk->limited_reset_at > 0;
    if (!is_known || (reset_at > 0 && reset_at < walk->limited_reset_at)) {
        walk->limited_headers = headers;
        walk->limited_reset_at = reset_at;
    }
}

void routing_walk_discard(step_walk *walk) {
    spisor_memory_release(walk->failure);
    cJSON_Delete(walk->log);
    cJSON_Delete(walk->notices);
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

char *routing_walk_target(const step_walk *walk, int index) {
    return routing_walk_is_own(walk, index)
               ? routing_formatted("%s", OWN_LOGIN)
               : routing_formatted("%s's %s", routing_walk_provider(walk, index), routing_walk_model(walk, index));
}

static void read_limited(const cJSON *limited, step_walk *walk) {
    const cJSON *reset_at = cJSON_GetObjectItemCaseSensitive(limited, "resetAt");
    walk->limited_headers = cJSON_GetObjectItemCaseSensitive(limited, "headers");
    walk->limited_reset_at = reset_at == NULL ? 0 : reset_at->valuedouble;
}

int routing_walk_read(const cJSON *json, step_walk *walk) {
    const cJSON *failure = cJSON_GetObjectItemCaseSensitive(json, "failure");
    const cJSON *limited = cJSON_GetObjectItemCaseSensitive(json, "limited");
    if (limited != NULL) {
        read_limited(limited, walk);
    }
    walk->requested = cJSON_GetObjectItemCaseSensitive(json, "requested")->valuestring;
    walk->chain = cJSON_GetObjectItemCaseSensitive(json, "chain");
    walk->index = (int)cJSON_GetObjectItemCaseSensitive(json, "index")->valuedouble;
    walk->served_before = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "servedBefore"));
    walk->is_own_model = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isOwnModel"));
    walk->is_count = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isCount"));
    walk->is_refreshed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "isRefreshed"));
    walk->interface_command = cJSON_GetObjectItemCaseSensitive(json, "interfaceCommand")->valuestring;
    return failure == NULL || routing_walk_remember_failure(walk, routing_formatted("%s", failure->valuestring));
}

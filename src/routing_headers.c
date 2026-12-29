#include "routing_headers.h"

#include "ascii_case.h"
#include "spisor/allocation.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "routing_upstream.h"

#define PROXY_PREFIX "proxy-"
#define URL_FIX "pass the request's path and query as url, such as /v1/messages"

static const char *const HOP_BY_HOP[] = {"connection", "keep-alive", "proxy-connection", "transfer-encoding",
                                         "upgrade",    "te",         "trailer"};
static const char *const REFRAMED[] = {"content-encoding", "content-length"};

static int is_hop_by_hop(const char *name) {
    return ascii_is_one_of_ignoring_case(name, HOP_BY_HOP, sizeof(HOP_BY_HOP) / sizeof(HOP_BY_HOP[0])) ||
           ascii_starts_with_ignoring_case(name, PROXY_PREFIX);
}

static int is_reframed(const char *name) {
    return ascii_is_one_of_ignoring_case(name, REFRAMED, sizeof(REFRAMED) / sizeof(REFRAMED[0]));
}

static int token_names(const char *start, const char *end, const char *name) {
    for (; start < end && *name != '\0'; start++, name++) {
        if (ascii_lower(*start) != ascii_lower(*name)) {
            return 0;
        }
    }
    return start == end && *name == '\0';
}

static int is_listed_in_connection(const char *connection, const char *name) {
    while (connection != NULL && *connection != '\0') {
        size_t token_length = strcspn(connection, ",");
        const char *start = connection;
        const char *end = connection + token_length;
        while (start < end && isspace((unsigned char)*start)) {
            start++;
        }
        while (end > start && isspace((unsigned char)end[-1])) {
            end--;
        }
        if (start < end && token_names(start, end, name)) {
            return 1;
        }
        connection += token_length;
        if (*connection == ',') {
            connection++;
        }
    }
    return 0;
}

static int is_named_by_a_connection_header(const cJSON *headers, const char *name) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, headers) {
        if (cJSON_IsString(entry) && ascii_equals_ignoring_case(entry->string, "connection") &&
            is_listed_in_connection(entry->valuestring, name)) {
            return 1;
        }
    }
    return 0;
}

static int is_dropped(const char *name, const cJSON *headers, int rewritten) {
    return is_hop_by_hop(name) || is_named_by_a_connection_header(headers, name) || (rewritten && is_reframed(name));
}

cJSON *routing_end_to_end_headers(const cJSON *headers, int rewritten) {
    cJSON *kept = cJSON_CreateObject();
    if (kept == NULL) {
        return NULL;
    }
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, headers) {
        if (cJSON_IsString(entry) && !is_dropped(entry->string, headers, rewritten) &&
            cJSON_AddStringToObject(kept, entry->string, entry->valuestring) == NULL) {
            cJSON_Delete(kept);
            return NULL;
        }
    }
    return kept;
}

static int is_set_by_the_proxy(const char *name) {
    return ascii_equals_ignoring_case(name, "host") || ascii_equals_ignoring_case(name, "content-length");
}

/** The key the placeholder authorization carries: what follows a `Bearer ` scheme, or the whole value without one. */
static const char *placeholder_key(const char *placeholder) {
    static const char scheme[] = "Bearer ";
    return ascii_starts_with_ignoring_case(placeholder, scheme) ? placeholder + sizeof scheme - 1 : placeholder;
}

/** The placeholder authorization a client sent, and the names of the headers its protocol carries a key in. */
typedef struct placeholder_credential {
    const char *authorization;
    const cJSON *key_headers;
} placeholder_credential;

static int is_key_header(const char *name, const cJSON *key_headers) {
    const cJSON *key_header;
    cJSON_ArrayForEach(key_header, key_headers) {
        if (ascii_equals_ignoring_case(name, key_header->valuestring)) {
            return 1;
        }
    }
    return 0;
}

int routing_is_placeholder(const char *name, const char *value, const char *placeholder) {
    return strcmp(value, placeholder) == 0 ||
           (!ascii_equals_ignoring_case(name, "authorization") && strcmp(value, placeholder_key(placeholder)) == 0);
}

static int is_placeholder_credential(const cJSON *entry, const placeholder_credential *placeholder) {
    return (ascii_equals_ignoring_case(entry->string, "authorization") ||
            is_key_header(entry->string, placeholder->key_headers)) &&
           routing_is_placeholder(entry->string, entry->valuestring, placeholder->authorization);
}

static void drop_what_the_proxy_replaces(cJSON *headers, const placeholder_credential *placeholder) {
    cJSON *entry = headers->child;
    while (entry != NULL) {
        cJSON *next = entry->next;
        if (is_set_by_the_proxy(entry->string) || is_placeholder_credential(entry, placeholder)) {
            cJSON_Delete(cJSON_DetachItemViaPointer(headers, entry));
        }
        entry = next;
    }
}

static cJSON *forwarded_headers(const cJSON *headers, const placeholder_credential *placeholder, const char *host) {
    cJSON *forwarded = routing_end_to_end_headers(headers, 0);
    if (forwarded == NULL) {
        return NULL;
    }
    drop_what_the_proxy_replaces(forwarded, placeholder);
    if (cJSON_AddStringToObject(forwarded, "host", host) == NULL) {
        cJSON_Delete(forwarded);
        return NULL;
    }
    return forwarded;
}

static int carries_credential(const char *name, const cJSON *key_headers) {
    return ascii_equals_ignoring_case(name, "authorization") || ascii_equals_ignoring_case(name, "cookie") ||
           is_key_header(name, key_headers);
}

static cJSON *take_secret_headers(cJSON *headers, const cJSON *key_headers) {
    cJSON *secret = cJSON_CreateObject();
    cJSON *entry = secret == NULL ? NULL : headers->child;
    while (entry != NULL) {
        cJSON *next = entry->next;
        if (carries_credential(entry->string, key_headers)) {
            cJSON_AddItemToArray(secret, cJSON_DetachItemViaPointer(headers, entry));
        }
        entry = next;
    }
    return secret;
}

static int sends_body(const char *method) {
    return strcmp(method, "GET") != 0 && strcmp(method, "HEAD") != 0;
}

static char *join_target(const char *base, const char *url) {
    size_t base_length = strlen(base);
    char *target = spisor_memory_allocate(base_length + strlen(url) + 1);
    if (target != NULL) {
        memcpy(target, base, base_length);
        strcpy(target + base_length, url);
    }
    return target;
}

typedef struct pass_through_arguments {
    const cJSON *upstream;
    const cJSON *url;
    const cJSON *headers;
    const cJSON *method;
    placeholder_credential placeholder;
} pass_through_arguments;

/** Adds both kinds of headers to the result, which owns each once it is added; 0 when memory runs out. */
static int add_headers(cJSON *result, const pass_through_arguments *arguments, const char *host) {
    cJSON *forwarded = forwarded_headers(arguments->headers, &arguments->placeholder, host);
    if (forwarded == NULL || !cJSON_AddItemToObject(result, "headers", forwarded)) {
        cJSON_Delete(forwarded);
        return 0;
    }
    cJSON *secret = take_secret_headers(forwarded, arguments->placeholder.key_headers);
    if (secret == NULL || !cJSON_AddItemToObject(result, "secretHeaders", secret)) {
        cJSON_Delete(secret);
        return 0;
    }
    return 1;
}

static cJSON *pass_through_answer(const routing_upstream *parts, const pass_through_arguments *arguments) {
    cJSON *result = cJSON_CreateObject();
    char *target = join_target(parts->base, arguments->url->valuestring);
    if (result == NULL || target == NULL || cJSON_AddStringToObject(result, "target", target) == NULL ||
        cJSON_AddBoolToObject(result, "sendsBody", sends_body(arguments->method->valuestring)) == NULL ||
        !add_headers(result, arguments, parts->host)) {
        cJSON_Delete(result);
        result = NULL;
    }
    spisor_memory_release(target);
    return result;
}

static pass_through_arguments read_pass_through_arguments(const cJSON *argument) {
    pass_through_arguments read = {
        cJSON_GetObjectItemCaseSensitive(argument, "upstream"),
        cJSON_GetObjectItemCaseSensitive(argument, "url"),
        cJSON_GetObjectItemCaseSensitive(argument, "headers"),
        cJSON_GetObjectItemCaseSensitive(argument, "method"),
        {cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(argument, "placeholderAuthorization")),
         cJSON_GetObjectItemCaseSensitive(argument, "placeholderKeyHeaders")},
    };
    return read;
}

static spisor_status refuse_url(const char *url, service_reply *reply) {
    char cause[512];
    snprintf(cause, sizeof(cause), "the url %.400s is not a path starting with /", url);
    return service_refuse(cause, URL_FIX, reply);
}

/** @implNote A url not starting with `/` would join onto the upstream's host, so it could name another host. */
static spisor_status answer_pass_through(const pass_through_arguments *arguments, service_reply *reply) {
    if (arguments->url->valuestring[0] != '/') {
        return refuse_url(arguments->url->valuestring, reply);
    }
    routing_upstream parts;
    spisor_status status = SPISOR_OK;
    if (!routing_read_upstream(arguments->upstream->valuestring, &parts, reply, &status)) {
        return status;
    }
    status = service_answer(pass_through_answer(&parts, arguments), reply);
    routing_free_upstream(&parts);
    return status;
}

spisor_status routing_pass_through_call(const cJSON *argument, service_reply *reply) {
    pass_through_arguments arguments = read_pass_through_arguments(argument);
    return answer_pass_through(&arguments, reply);
}

spisor_status routing_reply_headers_call(const cJSON *argument, service_reply *reply) {
    const cJSON *headers = cJSON_GetObjectItemCaseSensitive(argument, "headers");
    int rewritten = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(argument, "rewritten"));
    return service_answer(service_wrap("headers", routing_end_to_end_headers(headers, rewritten)), reply);
}

#include "routing_arrival.h"

#include "answer_storage.h"
#include "ascii_case.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "told_line.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FORBIDDEN_STATUS 403u
#define UNAVAILABLE_STATUS 503u
#define HEALTH_STATUS 200u
#define HEALTH_PATH "/health"
#define SECRET_SHAPE SPISOR_SHAPE_THROUGH(forebay_arrival_argument, secret)
#define EARLIER_SHAPE SPISOR_SHAPE_THROUGH(forebay_arrival_argument, earlier_secret_count)
#define PATH_SHAPE SPISOR_SHAPE_THROUGH(forebay_arrival_answer, notice)
#define HEADERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_arrival_answer, header_count)
#define LOOPBACK_ADDRESS "127.0.0.1"
#define LOOPBACK_NAME "localhost"

/** The value of the header the JavaScript Headers API reads: the exact name first, else the first ignoring case. */
static const char *header_value(const forebay_pair *headers, size_t count, const char *name) {
    const char *exact = NULL;
    for (size_t index = 0; index < count; index++) {
        if (strcmp(headers[index].name, name) == 0) {
            exact = headers[index].value;
        }
    }
    for (size_t index = 0; exact == NULL && index < count; index++) {
        if (ascii_equals_ignoring_case(headers[index].name, name)) {
            return header_value(headers, count, headers[index].name);
        }
    }
    return exact;
}

static int is_addressed_to_the_port(const forebay_pair *headers, size_t count, uint32_t port) {
    const char *host = header_value(headers, count, "host");
    char address[32];
    char name[32];
    snprintf(address, sizeof address, LOOPBACK_ADDRESS ":%u", (unsigned)port);
    snprintf(name, sizeof name, LOOPBACK_NAME ":%u", (unsigned)port);
    return host != NULL && (ascii_equals_ignoring_case(host, address) || ascii_equals_ignoring_case(host, name));
}

static int carries_an_origin(const forebay_pair *headers, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (ascii_equals_ignoring_case(headers[index].name, "origin")) {
            return 1;
        }
    }
    return 0;
}

static int is_health_probe(const char *path) {
    size_t length = strcspn(path, "?");
    return length == strlen(HEALTH_PATH) && strncmp(path, HEALTH_PATH, length) == 0;
}

static spisor_status refuse_arrival(uint32_t port, forebay_arrival_answer *answer) {
    char message[160];
    snprintf(message, sizeof message,
             "the proxy answers only requests to " LOOPBACK_ADDRESS ":%u or " LOOPBACK_NAME ":%u that carry no Origin",
             (unsigned)port, (unsigned)port);
    if (!forebay_storage_text(&answer->storage, message, &answer->message)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->kind = FOREBAY_ARRIVAL_REFUSE;
    answer->reply_kind = FOREBAY_REPLY_PROXY_ERROR;
    answer->status = FORBIDDEN_STATUS;
    return SPISOR_OK;
}

static spisor_status refuse_stranger(forebay_arrival_answer *answer) {
    answer->kind = FOREBAY_ARRIVAL_REFUSE;
    answer->reply_kind = FOREBAY_REPLY_PROXY_ERROR;
    answer->status = FORBIDDEN_STATUS;
    answer->message = "the proxy answers only the application it was started for: start that one through its loader";
    if (spisor_has_shape(answer->size, PATH_SHAPE)) {
        answer->is_stranger = 1;
        answer->notice = TOLD_STRANGER;
    }
    return SPISOR_OK;
}

/** @implNote Reads every byte whatever differs, since the time a comparison takes would else tell how many were right. */
static int is_same_secret(const char *given, size_t length, const char *secret) {
    volatile unsigned char difference = 0;
    if (length != strlen(secret)) {
        return 0;
    }
    for (size_t index = 0; index < length; index++) {
        difference |= (unsigned char)(given[index] ^ secret[index]);
    }
    return difference == 0;
}

/** What of the path is after the secret it has to begin with, NULL when it does not. */
static const char *after_secret(const char *path, const char *secret) {
    if (path[0] != '/') {
        return NULL;
    }
    size_t length = strcspn(path + 1, "/?");
    return is_same_secret(path + 1, length, secret) ? path + 1 + length : NULL;
}

/**
 * Refuses a window of a session that ended, which was left open or running.
 *
 * @implNote Never with a 403: an application takes that for its own login refused. Nobody else is told, as it is the user's.
 */
static spisor_status refuse_outdated(forebay_arrival_answer *answer) {
    static const forebay_pair final[1] = {{"x-should-retry", "false"}};
    answer->kind = FOREBAY_ARRIVAL_REFUSE;
    answer->reply_kind = FOREBAY_REPLY_API_ERROR;
    answer->status = UNAVAILABLE_STATUS;
    answer->message = "this window belongs to a session that has ended: close it and start again";
    if (spisor_has_shape(answer->size, HEADERS_SHAPE)) {
        answer->headers = final;
        answer->header_count = 1;
    }
    return SPISOR_OK;
}

static int has_earlier_secret(const forebay_arrival_argument *argument) {
    size_t count = spisor_has_shape(argument->size, EARLIER_SHAPE) ? argument->earlier_secret_count : 0;
    int is_earlier = 0;
    for (size_t index = 0; index < count; index++) {
        is_earlier |= after_secret(argument->path, argument->earlier_secrets[index]) != NULL;
    }
    return is_earlier;
}

static spisor_status route_arrival(const char *path, forebay_arrival_answer *answer) {
    if (spisor_has_shape(answer->size, PATH_SHAPE) && !forebay_storage_text(&answer->storage, path, &answer->path)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->kind = FOREBAY_ARRIVAL_ROUTE;
    return SPISOR_OK;
}

/** Routes what comes after the secret, which is the root when the path ends there. */
static spisor_status route_rest(const char *rest, forebay_arrival_answer *answer) {
    if (rest[0] == '/') {
        return route_arrival(rest, answer);
    }
    char *path = spisor_memory_allocate(strlen(rest) + 2);
    if (path == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    path[0] = '/';
    memcpy(path + 1, rest, strlen(rest) + 1);
    spisor_status status = route_arrival(path, answer);
    spisor_memory_release(path);
    return status;
}

static void answer_health(forebay_arrival_answer *answer) {
    answer->kind = FOREBAY_ARRIVAL_HEALTH;
    answer->status = HEALTH_STATUS;
    answer->content_type = "text/plain";
    answer->body = "ok";
}

/** @implNote A host too old to be handed the path without the secret would send it on, so it is refused, never served. */
static spisor_status admit_with_secret(const forebay_arrival_argument *argument, forebay_arrival_answer *answer) {
    const char *rest = spisor_has_shape(answer->size, PATH_SHAPE) ? after_secret(argument->path, argument->secret) : NULL;
    if (rest != NULL && is_health_probe(rest)) {
        answer_health(answer);
        return SPISOR_OK;
    }
    if (rest != NULL) {
        return route_rest(rest, answer);
    }
    return has_earlier_secret(argument) ? refuse_outdated(answer) : refuse_stranger(answer);
}

spisor_status routing_decide_arrival(const forebay_arrival_argument *argument, forebay_arrival_answer *answer) {
    if (carries_an_origin(argument->headers, argument->header_count) ||
        !is_addressed_to_the_port(argument->headers, argument->header_count, argument->port)) {
        return refuse_arrival(argument->port, answer);
    }
    if (is_health_probe(argument->path)) {
        answer_health(answer);
        return SPISOR_OK;
    }
    int asks_for_secret = spisor_has_shape(argument->size, SECRET_SHAPE) && argument->secret != NULL;
    return asks_for_secret ? admit_with_secret(argument, answer) : route_arrival(argument->path, answer);
}

static spisor_status refuse_the_setting(const cJSON *value, const char *interface_command, service_reply *reply) {
    char *printed = cJSON_PrintUnformatted(value);
    char *cause = printed == NULL ? NULL : routing_formatted("proxy.port is %s, which is no port", printed);
    char *fix = routing_formatted("set proxy.port to a port from 1 to 65535 with %s loader settings", interface_command);
    spisor_status status =
        cause == NULL || fix == NULL ? service_out_of_memory(reply) : service_refuse(cause, fix, reply);
    spisor_memory_release(printed);
    spisor_memory_release(cause);
    spisor_memory_release(fix);
    return status;
}

static spisor_status refuse_the_listen(int port, const cJSON *failure, const char *interface_command,
                                       service_reply *reply) {
    const char *detail = cJSON_GetObjectItemCaseSensitive(failure, "detail")->valuestring;
    int in_use = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(failure, "inUse"));
    char *reason =
        in_use ? routing_formatted("is already in use") : routing_formatted("cannot be listened on (%s)", detail);
    if (reason == NULL) {
        return service_out_of_memory(reply);
    }
    char *cause = routing_formatted("port %d on " LOOPBACK_ADDRESS " %s, so the proxy cannot listen", port, reason);
    char *fix = routing_formatted("stop what listens on port %d, or choose a free one as proxy.port with %s loader settings",
                                  port, interface_command);
    spisor_status status =
        cause == NULL || fix == NULL ? service_out_of_memory(reply) : service_refuse(cause, fix, reply);
    spisor_memory_release(reason);
    spisor_memory_release(cause);
    spisor_memory_release(fix);
    return status;
}

static spisor_status answer_the_port(int port, service_reply *reply) {
    cJSON *answer = cJSON_CreateObject();
    if (answer == NULL || cJSON_AddNumberToObject(answer, "port", port) == NULL ||
        cJSON_AddStringToObject(answer, "address", LOOPBACK_ADDRESS) == NULL) {
        cJSON_Delete(answer);
        answer = NULL;
    }
    return service_answer(answer, reply);
}

static spisor_status decide_the_port(const cJSON *value, const char *interface_command, const cJSON *failure,
                                     service_reply *reply) {
    if (!routing_is_port(value)) {
        return refuse_the_setting(value, interface_command, reply);
    }
    if (failure != NULL) {
        return refuse_the_listen((int)value->valuedouble, failure, interface_command, reply);
    }
    return answer_the_port((int)value->valuedouble, reply);
}

spisor_status routing_port_call(const cJSON *argument, service_reply *reply) {
    return decide_the_port(cJSON_GetObjectItemCaseSensitive(argument, "value"),
                           cJSON_GetObjectItemCaseSensitive(argument, "interfaceCommand")->valuestring,
                           cJSON_GetObjectItemCaseSensitive(argument, "failure"), reply);
}

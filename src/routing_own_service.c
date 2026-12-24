#include "routing_own_service.h"

#include <string.h>

#include "ascii_case.h"
#include "definition_support.h"
#include "routing_arguments.h"
#include "routing_headers.h"
#include "spisor/definition.h"

#define RENEWAL_MILLISECONDS 60000
#define OWN_SERVICE_SHAPE SPISOR_SHAPE_THROUGH(forebay_own_service, sign_in)
#define OWN_LOGIN_SHAPE SPISOR_SHAPE_THROUGH(forebay_own_service, login)

int routing_is_own_service(const forebay_own_service *service) {
    return spisor_has_shape(service->size, OWN_SERVICE_SHAPE) && routing_are_pairs(service->headers, service->header_count) &&
           service->placeholder_authorization != NULL &&
           routing_are_texts(service->placeholder_key_headers, service->placeholder_key_header_count) &&
           routing_are_texts(service->models, service->model_count) && forebay_is_finite(service->now) &&
           forebay_is_finite(service->rest_until) && forebay_is_finite(service->refused_at) && service->sign_in != NULL;
}

static int carries_a_key(const forebay_own_service *service, const char *name) {
    if (ascii_equals_ignoring_case(name, "authorization")) {
        return 1;
    }
    for (size_t index = 0; index < service->placeholder_key_header_count; index++) {
        if (ascii_equals_ignoring_case(name, service->placeholder_key_headers[index])) {
            return 1;
        }
    }
    return 0;
}

static int is_blank(const char *text) {
    return text[strspn(text, " \t")] == '\0';
}

static int has_login(const forebay_own_service *service) {
    for (size_t index = 0; index < service->header_count; index++) {
        const forebay_pair *header = &service->headers[index];
        if (carries_a_key(service, header->name) && !is_blank(header->value) &&
            !routing_is_placeholder(header->name, header->value, service->placeholder_authorization)) {
            return 1;
        }
    }
    return 0;
}

/** Whether the client was handed a refusal of this login, or of another just now, so that asking it to renew was no help. */
static int had_its_renewal(const forebay_own_service *service) {
    return service->refused_at > 0 &&
           (service->is_refused_login || service->now - service->refused_at < RENEWAL_MILLISECONDS);
}

static const char *name_of_login(const forebay_own_service *service) {
    return spisor_has_shape(service->size, OWN_LOGIN_SHAPE) && service->login != NULL ? service->login : "own login";
}

cJSON *routing_own_service_json(const forebay_own_service *service) {
    cJSON *json = cJSON_CreateObject();
    if (json == NULL || cJSON_AddBoolToObject(json, "hasLogin", has_login(service)) == NULL ||
        cJSON_AddNumberToObject(json, "now", service->now) == NULL ||
        (service->has_rest_until && cJSON_AddNumberToObject(json, "restUntil", service->rest_until) == NULL) ||
        !routing_add_json(json, "models", routing_texts_json(service->models, service->model_count)) ||
        cJSON_AddBoolToObject(json, "hasBody", service->has_body != 0) == NULL ||
        cJSON_AddBoolToObject(json, "hadItsRenewal", had_its_renewal(service)) == NULL ||
        cJSON_AddStringToObject(json, "signIn", service->sign_in) == NULL ||
        cJSON_AddStringToObject(json, "login", name_of_login(service)) == NULL) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

int routing_own_has_login(const cJSON *own) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(own, "hasLogin"));
}

double routing_own_rest(const cJSON *own) {
    const cJSON *rest = cJSON_GetObjectItemCaseSensitive(own, "restUntil");
    const cJSON *now = cJSON_GetObjectItemCaseSensitive(own, "now");
    return rest != NULL && rest->valuedouble > now->valuedouble ? rest->valuedouble : 0;
}

const char *routing_own_login_name(const cJSON *own) {
    return cJSON_GetObjectItemCaseSensitive(own, "login")->valuestring;
}

int routing_own_had_its_renewal(const cJSON *own) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(own, "hadItsRenewal"));
}

int routing_own_gives_way(int status) {
    static const int statuses[] = {ROUTING_LOGIN_REFUSED, 402, 403, 429, 502, 503, 504, 529};
    for (size_t index = 0; index < sizeof statuses / sizeof statuses[0]; index++) {
        if (statuses[index] == status) {
            return 1;
        }
    }
    return 0;
}

#include <stdio.h>
#include <string.h>

#include "anthropic_operations.h"
#include "definition_support.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"

#define ERROR_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_error_argument, message)
#define LISTING_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_model_listing_argument, model_count)
#define LISTED_PROVIDERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_model_listing_argument, provider_count)
#define LOOKUP_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_model_lookup_argument, id)
#define LOOKUP_PROVIDERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_model_lookup_argument, provider_count)
#define OK_STATUS 200u
#define NOT_FOUND_STATUS 404u
#define NO_STATUS 0u
#define MEMBER_NAME_LIMIT 96

/** What a listing and a lookup read alike: the entries routing decided and who provides each, unless the caller leaves it out. */
typedef struct listing_view {
    const forebay_catalog_model *models;
    size_t model_count;
    const char *const *providers;
    size_t provider_count;
} listing_view;

/** The view of a listing or a lookup argument, which name these members alike; the providers of one that reaches providers_shape. */
#define LISTING_VIEW_OF(argument, providers_shape)                                                          \
    (spisor_has_shape((argument)->size, providers_shape)                                                    \
         ? (listing_view){(argument)->models, (argument)->model_count, (argument)->providers,               \
                          (argument)->provider_count}                                                       \
         : (listing_view){(argument)->models, (argument)->model_count, NULL, 0})

static const char LISTED_CREATED_AT[] = "2025-01-01T00:00:00Z";

cJSON *anthropic_error_object(wire_writer *writer, const char *error_type, const char *message) {
    cJSON *wire = wire_new_object(writer);
    cJSON *error = wire_new_object(writer);
    wire_set_text(writer, wire, "type", "error");
    wire_set_text(writer, error, "type", error_type);
    wire_set_text(writer, error, "message", message);
    wire_set(writer, wire, "error", error);
    return wire;
}

/** The wire's `error.type` of a reply, that of an API error for a newer kind, and NULL for none. */
static const char *error_type_of(uint32_t reply_kind) {
    switch (reply_kind) {
    case FOREBAY_REPLY_PROXY_ERROR:
        return "loader_proxy_error";
    case FOREBAY_REPLY_RATE_LIMITED:
        return "rate_limit_error";
    case FOREBAY_REPLY_INVALID_REQUEST:
        return "invalid_request_error";
    default:
        return reply_kind == 0 ? NULL : "api_error";
    }
}

spisor_status anthropic_error_envelope(void *context, const forebay_anthropic_error_argument *argument,
                                       forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, ERROR_SHAPE) ||
        !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's error_envelope");
    }
    const char *error_type = error_type_of(argument->reply_kind);
    if (error_type == NULL) {
        return forebay_refuse_member(refusal, "reply_kind", "a forebay_reply_kind");
    }
    if (argument->message == NULL) {
        return forebay_refuse_member(refusal, "message", "a text");
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = anthropic_error_object(&writer, error_type, argument->message);
    return anthropic_finish_reply(&writer, wire, NO_STATUS, answer, refusal);
}

/** The refusal of an entry's member named by its position; the longest name, a 20-digit index, fits the buffer. */
static spisor_status refuse_entry_member(spisor_refusal *refusal, size_t index, const char *member) {
    char name[MEMBER_NAME_LIMIT];
    snprintf(name, sizeof name, "models[%zu].%s", index, member);
    return forebay_refuse_member(refusal, name, "a text");
}

static spisor_status check_providers(const listing_view *view, spisor_refusal *refusal) {
    char name[MEMBER_NAME_LIMIT];
    if (view->provider_count == 0) {
        return SPISOR_OK;
    }
    if (view->providers == NULL || view->provider_count != view->model_count) {
        return forebay_refuse_member(refusal, "providers", "as many texts as there are models, or none");
    }
    for (size_t index = 0; index < view->provider_count; index++) {
        if (view->providers[index] == NULL) {
            snprintf(name, sizeof name, "providers[%zu]", index);
            return forebay_refuse_member(refusal, name, "a text");
        }
    }
    return SPISOR_OK;
}

static spisor_status check_listing(const listing_view *view, spisor_refusal *refusal) {
    if (view->models == NULL && view->model_count > 0) {
        return forebay_refuse_member(refusal, "models", "a pointer to model_count entries");
    }
    for (size_t index = 0; index < view->model_count; index++) {
        if (view->models[index].id == NULL) {
            return refuse_entry_member(refusal, index, "id");
        }
        if (view->models[index].name == NULL) {
            return refuse_entry_member(refusal, index, "name");
        }
    }
    return check_providers(view, refusal);
}

static cJSON *listed_model_object(wire_writer *writer, const listing_view *view, size_t index) {
    const forebay_catalog_model *model = &view->models[index];
    cJSON *object = wire_new_object(writer);
    wire_set_text(writer, object, "type", "model");
    wire_set_text(writer, object, "id", model->id);
    wire_set_text(writer, object, "display_name", model->name);
    wire_set_text(writer, object, "created_at", LISTED_CREATED_AT);
    if (model->has_context) {
        wire_set_count(writer, object, "max_input_tokens", model->context);
    }
    if (model->has_output) {
        wire_set_count(writer, object, "max_tokens", model->output);
    }
    if (view->provider_count > 0) {
        wire_set_text(writer, object, "provider", view->providers[index]);
    }
    return object;
}

static cJSON *listed_models(wire_writer *writer, const listing_view *view) {
    cJSON *listed = wire_new_array(writer);
    for (size_t index = 0; index < view->model_count; index++) {
        wire_append(writer, listed, listed_model_object(writer, view, index));
    }
    return listed;
}

/** The id of the first or last of the listed models, NULL for none. */
static const char *edge_id(const cJSON *listed, int last) {
    int index = last ? cJSON_GetArraySize(listed) - 1 : 0;
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(listed, index), "id"));
}

spisor_status anthropic_model_listing(void *context, const forebay_anthropic_model_listing_argument *argument,
                                      forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, LISTING_SHAPE) ||
        !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's model_listing");
    }
    listing_view view = LISTING_VIEW_OF(argument, LISTED_PROVIDERS_SHAPE);
    spisor_status checked = check_listing(&view, refusal);
    if (checked != SPISOR_OK) {
        return checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    cJSON *wire = wire_new_object(&writer);
    wire_set(&writer, wire, "data", listed_models(&writer, &view));
    const cJSON *attached = cJSON_GetObjectItemCaseSensitive(wire, "data");
    wire_set_text_or_null(&writer, wire, "first_id", edge_id(attached, 0));
    wire_set_text_or_null(&writer, wire, "last_id", edge_id(attached, 1));
    wire_set_flag(&writer, wire, "has_more", 0);
    return anthropic_finish_reply(&writer, wire, OK_STATUS, answer, refusal);
}

/** The index of the first entry `id` names, the count of them for none. */
static size_t index_named(const listing_view *view, const char *id) {
    size_t index = 0;
    while (index < view->model_count && strcmp(view->models[index].id, id) != 0) {
        index++;
    }
    return index;
}

/** The wire object of the not_found_error for `id`, NULL once the writer has failed. */
static cJSON *not_found_object(wire_writer *writer, const char *id) {
    static const char prefix[] = "model not found: ";
    size_t prefix_length = sizeof prefix - 1;
    size_t id_length = strlen(id);
    char *message = spisor_memory_allocate(prefix_length + id_length + 1);
    if (message == NULL) {
        writer->status = SPISOR_OUT_OF_MEMORY;
        return NULL;
    }
    memcpy(message, prefix, prefix_length);
    memcpy(message + prefix_length, id, id_length + 1);
    cJSON *wire = anthropic_error_object(writer, "not_found_error", message);
    spisor_memory_release(message);
    return wire;
}

static spisor_status check_lookup(const forebay_anthropic_model_lookup_argument *argument, const listing_view *view,
                                  spisor_refusal *refusal) {
    spisor_status checked = check_listing(view, refusal);
    if (checked == SPISOR_OK && argument->id == NULL) {
        checked = forebay_refuse_member(refusal, "id", "a text");
    }
    return checked;
}

spisor_status anthropic_model_lookup(void *context, const forebay_anthropic_model_lookup_argument *argument,
                                     forebay_anthropic_model_lookup_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, LOOKUP_SHAPE) ||
        !anthropic_lookup_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, "anthropic's model_lookup");
    }
    listing_view view = LISTING_VIEW_OF(argument, LOOKUP_PROVIDERS_SHAPE);
    spisor_status checked = check_lookup(argument, &view, refusal);
    if (checked != SPISOR_OK) {
        return checked;
    }
    wire_writer writer = {SPISOR_OK, NULL};
    size_t index = index_named(&view, argument->id);
    int is_found = index < view.model_count;
    cJSON *wire = is_found ? listed_model_object(&writer, &view, index) : not_found_object(&writer, argument->id);
    forebay_anthropic_body_answer body = SPISOR_INIT(forebay_anthropic_body_answer);
    spisor_status status = anthropic_finish_body(&writer, wire, &body, refusal);
    if (status == SPISOR_OK) {
        answer->bytes = body.bytes;
        answer->length = body.length;
        answer->storage = body.storage;
        answer->found = is_found ? 1 : 0;
        anthropic_head_lookup(answer, is_found ? OK_STATUS : NOT_FOUND_STATUS);
    }
    return status;
}


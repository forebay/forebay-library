#include <string.h>

#include "anthropic_cut.h"
#include "answer_storage.h"
#include "cJSON.h"
#include "naula/json.h"
#include "spisor/definition.h"
#include "wire_refusal.h"

#define BODY_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_body_argument, length)
#define ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_prompt_models_answer, storage)

static const char *model_of(const cJSON *request) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(request, "model"));
}

static int is_listed(const char *const *models, size_t count, const char *model) {
    for (size_t index = 0; index < count; index++) {
        if (strcmp(models[index], model) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Adds the model a request names, unless it is there; 0 for a request that names none, *failed set out of memory. */
static int add_model(const cJSON *request, void **storage, const char **models, size_t *count, int *failed) {
    const char *model = model_of(request);
    if (model == NULL || is_listed(models, *count, model)) {
        return model != NULL;
    }
    *failed = !forebay_storage_text(storage, model, &models[*count]);
    *count += (size_t)!*failed;
    return !*failed;
}

/** The models of a batch's requests, or of the one request a body is, none when one of them names none. */
static spisor_status read_models(const cJSON *root, forebay_anthropic_prompt_models_answer *answer) {
    const cJSON *requests = cJSON_GetObjectItemCaseSensitive(root, "requests");
    const cJSON *batch = cJSON_IsArray(requests) ? requests : NULL;
    size_t room = batch == NULL ? 1 : (size_t)cJSON_GetArraySize(batch);
    const char **models = forebay_storage_array(&answer->storage, room, sizeof *models);
    size_t count = 0;
    int failed = room > 0 && models == NULL;
    int is_named = !failed && room > 0;
    const cJSON *request = NULL;
    if (is_named && batch == NULL) {
        is_named = add_model(root, &answer->storage, models, &count, &failed);
    }
    cJSON_ArrayForEach(request, batch) {
        is_named = is_named && add_model(cJSON_GetObjectItemCaseSensitive(request, "params"), &answer->storage, models, &count, &failed);
    }
    if (failed || !is_named) {
        forebay_storage_release(answer->storage);
        answer->storage = NULL;
        return failed ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    answer->models = models;
    answer->model_count = count;
    return SPISOR_OK;
}

spisor_status anthropic_prompt_models(void *context, const forebay_anthropic_body_argument *argument,
                                      forebay_anthropic_prompt_models_answer *answer, spisor_refusal *refusal) {
    (void)context;
    if (argument == NULL || !spisor_has_shape(argument->size, BODY_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, ANSWER_SHAPE, answer->model_count)) {
        return spisor_refuse_shape(refusal, "anthropic's prompt_models");
    }
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    cJSON *root = NULL;
    const char *reason = NULL;
    naula_status parsed = argument->length == 0
                              ? NAULA_OK
                              : naula_json_parse_keeping_last_value(argument->bytes, argument->length, &root, &reason);
    spisor_status status = parsed == NAULA_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY
                           : cJSON_IsObject(root)        ? read_models(root, answer)
                                                         : SPISOR_OK;
    cJSON_Delete(root);
    return status;
}

void anthropic_release_prompt_models(void *context, forebay_anthropic_prompt_models_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ANSWER_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, ANSWER_SHAPE);
    }
}

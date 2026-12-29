#include "model_id.h"

#include <string.h>

int model_id_is_provider_name(const char *name) {
    return name[strcspn(name, ":/")] == '\0';
}

int model_id_names_any(const char *id) {
    size_t length = strcspn(id, ":/");
    return length > 0 && id[length] == ':';
}

int model_id_names(const char *id, const char *provider) {
    size_t length = strlen(provider);
    return length > 0 && strncmp(id, provider, length) == 0 && id[length] == ':';
}

int model_id_names_one_of(const char *id, const char *const *providers, size_t count) {
    for (size_t index = 0; index < count; index++) {
        if (model_id_names(id, providers[index])) {
            return 1;
        }
    }
    return 0;
}

int model_id_is_full(const char *id, const forebay_model_source *source) {
    return model_id_names(id, source->provider) && strcmp(id + strlen(source->provider) + 1, source->model) == 0;
}

int model_id_means(const char *id, const forebay_model_source *source) {
    return strcmp(id, source->model) == 0 || model_id_is_full(id, source);
}

int model_id_is_shared(const forebay_model_source *sources, size_t count, size_t at) {
    const forebay_model_source *source = &sources[at];
    for (size_t index = 0; index < count; index++) {
        if (strcmp(sources[index].provider, source->provider) != 0 && strcmp(sources[index].model, source->model) == 0) {
            return 1;
        }
    }
    return 0;
}

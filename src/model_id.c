#include "model_id.h"

#include <string.h>

int model_id_is_provider_name(const char *name) {
    return name[strcspn(name, ":/")] == '\0';
}

int model_id_is_full(const char *id, const forebay_model_source *source) {
    size_t length = strlen(source->provider);
    return strncmp(id, source->provider, length) == 0 && id[length] == ':' && strcmp(id + length + 1, source->model) == 0;
}

int model_id_means(const char *id, const forebay_model_source *source) {
    return strcmp(id, source->model) == 0 || model_id_is_full(id, source);
}

int model_id_needs_full(const forebay_model_source *sources, size_t count, size_t at) {
    const forebay_model_source *source = &sources[at];
    for (size_t index = 0; index < count; index++) {
        int is_of_another = strcmp(sources[index].provider, source->provider) != 0;
        if ((is_of_another && strcmp(sources[index].model, source->model) == 0) ||
            model_id_is_full(source->model, &sources[index])) {
            return 1;
        }
    }
    return 0;
}

#include "routing_model_takes.h"

#include <string.h>

#include "answer_storage.h"

static int is_among(const forebay_catalog_model *model, const char *name) {
    for (size_t index = 0; index < model->take_count; index++) {
        if (strcmp(model->takes[index], name) == 0) {
            return 1;
        }
    }
    return 0;
}

static void forget_takes(forebay_catalog_model *model) {
    model->has_takes = 0;
    model->takes = NULL;
    model->take_count = 0;
}

int routing_copy_takes(void **storage, const forebay_catalog_model *from, forebay_catalog_model *to) {
    forget_takes(to);
    if (!from->has_takes) {
        return 1;
    }
    const char **names = forebay_storage_array(storage, from->take_count, sizeof *names);
    if (names == NULL && from->take_count > 0) {
        return 0;
    }
    for (size_t index = 0; index < from->take_count; index++) {
        if (!forebay_storage_text(storage, from->takes[index], &names[index])) {
            return 0;
        }
    }
    to->has_takes = 1;
    to->takes = names;
    to->take_count = from->take_count;
    return 1;
}

void routing_narrow_takes(forebay_catalog_model *kept, const forebay_catalog_model *other) {
    if (!kept->has_takes || other == NULL || !other->has_takes) {
        forget_takes(kept);
        return;
    }
    const char **names = (const char **)kept->takes;
    size_t count = 0;
    for (size_t index = 0; index < kept->take_count; index++) {
        if (is_among(other, names[index])) {
            names[count++] = names[index];
        }
    }
    kept->take_count = count;
}

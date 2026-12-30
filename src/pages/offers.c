#include "pages/offers.h"

#include "pages/declared.h"

/** The largest number up to which each whole one is told from the next, so that what is shown is what was said. */
#define LARGEST_CONTEXT 9007199254740991.0

static double context_of(const cJSON *model) {
    const cJSON *context = cJSON_GetObjectItemCaseSensitive(model, "context");
    return cJSON_IsNumber(context) && context->valuedouble >= 1 && context->valuedouble <= LARGEST_CONTEXT
               ? context->valuedouble
               : 0;
}

const char *offers_provider(const connector *of) {
    const char *provider = declared_text(of->listing, "provider");
    return provider == NULL ? of->id : provider;
}

static offer offer_of(const connector *of, const cJSON *model) {
    const char *name = declared_text(model, "name");
    const char *item = declared_text(model, "item");
    offer made = {.of = of, .model = declared_text(model, "id"), .context = context_of(model)};
    made.name = name == NULL ? made.model : name;
    made.provider = offers_provider(of);
    made.item = item == NULL ? NULL : declared_item(of->listing, item);
    return made;
}

void offers_each(const pages_state *pages, int (*each)(void *context, const offer *offer), void *context) {
    for (size_t index = 0; index < pages->known.count; index++) {
        const connector *of = &pages->known.connectors[index];
        const cJSON *model = NULL;
        cJSON_ArrayForEach(model, cJSON_GetObjectItemCaseSensitive(of->listing, "models")) {
            const offer made = offer_of(of, model);
            if (made.model != NULL && !each(context, &made)) {
                return;
            }
        }
    }
}

const char *offers_row(sheet *sheet, const offer *offer) {
    return sheet_joined(sheet, "model/", offer->of->id, "/", offer->model, NULL);
}

#include "routing_step_output.h"

#include "service_support.h"

static const cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

static const cJSON *output_of(const cJSON *entry, const cJSON *catalog, const cJSON *profile) {
    const cJSON *offered = member_of(catalog, cJSON_GetStringValue(member_of(entry, "provider")));
    const cJSON *model = member_of(member_of(offered, "models"), cJSON_GetStringValue(member_of(entry, "model")));
    const cJSON *own = member_of(model, "output");
    return own != NULL ? own : member_of(profile, "defaultOutput");
}

int routing_chain_take_outputs(cJSON *chain, const cJSON *catalog, const cJSON *profile) {
    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        const cJSON *output = output_of(entry, catalog, profile);
        if (output != NULL && !service_add(entry, "output", cJSON_Duplicate(output, 1))) {
            return 0;
        }
    }
    return 1;
}

#include "routing_step_output.h"

#include <math.h>
#include <stdlib.h>

#include "routing_arguments.h"
#include "routing_support.h"
#include "service_support.h"

/** A reply gets one part in this many of a context, which is what a launch keeps free of it for one (`output.share`). */
#define REPLY_PARTS_OF_CONTEXT 4

static const cJSON *member_of(const cJSON *object, const char *name) {
    return cJSON_GetObjectItemCaseSensitive(object, name);
}

static const cJSON *model_of(const cJSON *entry, const cJSON *catalog) {
    const cJSON *offered = member_of(catalog, cJSON_GetStringValue(member_of(entry, "provider")));
    return member_of(member_of(offered, "models"), cJSON_GetStringValue(member_of(entry, "model")));
}

static const cJSON *output_of(const cJSON *entry, const cJSON *catalog, const cJSON *profile) {
    const cJSON *own = member_of(model_of(entry, catalog), "output");
    return own != NULL ? own : member_of(profile, "defaultOutput");
}

/** The model's context in the catalog, 0 for unknown. */
static double context_of(const cJSON *entry, const cJSON *catalog) {
    const char *digits = cJSON_GetStringValue(member_of(model_of(entry, catalog), "context"));
    return digits == NULL ? 0 : strtod(digits, NULL);
}

/** Gives the entry the most it can write of a reply the application measured for its own model; 0 when memory runs out. */
static int take_most_output(cJSON *entry, const cJSON *output, double context) {
    double limit = output == NULL ? 0 : strtod(output->valuestring, NULL);
    double share = floor(context / REPLY_PARTS_OF_CONTEXT);
    double most = limit > 0 && (share < 1 || limit < share) ? limit : share;
    return most < 1 || service_add(entry, "mostOutput", routing_count_json((uint64_t)most));
}

int routing_chain_take_outputs(cJSON *chain, const cJSON *catalog, const cJSON *profile) {
    int is_owns = routing_holds_own_login(chain);
    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, chain) {
        const cJSON *output = output_of(entry, catalog, profile);
        if (output != NULL && !service_add(entry, "output", cJSON_Duplicate(output, 1))) {
            return 0;
        }
        if (is_owns && !routing_is_own_login(entry) &&
            !take_most_output(entry, output, context_of(entry, catalog))) {
            return 0;
        }
    }
    return 1;
}

#include "routing_plan.h"

#include <string.h>

#include "model_id.h"
#include "routing_support.h"
#include "spisor/allocation.h"

typedef int (*provider_test)(const cJSON *provider, int saw_any);

static int is_true(const cJSON *provider, const char *name) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(provider, name));
}

static const char *text_of(const cJSON *object, const char *name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
}

static const cJSON *planned_of(const cJSON *plan) {
    return cJSON_GetObjectItemCaseSensitive(plan, "planned");
}

static int is_of_next(const cJSON *provider, int saw_any) {
    (void)saw_any;
    return is_true(provider, "next");
}

/** @implNote A layer can serve a moment before its provider is offered here, so while none was seen one that serves is due. */
static int may_come(const cJSON *provider, int saw_any) {
    return !is_of_next(provider, saw_any) &&
           (is_true(provider, "awaited") || (is_true(provider, "serving") && !saw_any));
}

static int will_not_come(const cJSON *provider, int saw_any) {
    return !is_of_next(provider, saw_any) && !is_true(provider, "serving") && !may_come(provider, saw_any);
}

static int is_switched_off(const cJSON *provider, int saw_any) {
    (void)saw_any;
    return is_true(provider, "off");
}

int routing_plan_is_empty(const cJSON *plan) {
    const cJSON *provider = NULL;
    if (plan == NULL || text_of(plan, "unknown") != NULL) {
        return 0;
    }
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (!is_of_next(provider, 0)) {
            return 0;
        }
    }
    return 1;
}

int routing_plan_names_nobody(const cJSON *plan) {
    return plan != NULL && text_of(plan, "unknown") == NULL && cJSON_GetArraySize(planned_of(plan)) == 0;
}

int routing_plan_awaits(const cJSON *plan, int saw_any) {
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (may_come(provider, saw_any)) {
            return 1;
        }
    }
    return 0;
}

const char *routing_plan_named_by(const cJSON *plan, const char *id) {
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (model_id_names(id, text_of(provider, "id"))) {
            return text_of(provider, "id");
        }
    }
    return NULL;
}

static int holds_any(const cJSON *plan, const cJSON *names) {
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (routing_is_listed(names, text_of(provider, "id"))) {
            return 1;
        }
    }
    return 0;
}

/** Appends `text` to `*joined` after ", ", or as its beginning; 0 when memory runs out, `*joined` then freed and NULL. */
static int append(char **joined, char *text) {
    char *longer = text == NULL ? NULL : routing_formatted("%s%s%s", *joined == NULL ? "" : *joined,
                                                           *joined == NULL ? "" : ", ", text);
    spisor_memory_release(text);
    spisor_memory_release(*joined);
    *joined = longer;
    return longer != NULL;
}

/** How the providers that pass a test read in a sentence: their names, how many, and why the first is one. */
typedef struct blamed {
    char *names;
    int count;
    const char *reason;
} blamed;

/** Whether another plugin before this one goes by the same name and passes the test too. */
static int is_named_before(const cJSON *plan, const cJSON *provider, int saw_any, provider_test test) {
    const cJSON *earlier = NULL;
    cJSON_ArrayForEach(earlier, planned_of(plan)) {
        if (earlier == provider) {
            return 0;
        }
        if (strcmp(text_of(earlier, "id"), text_of(provider, "id")) == 0 && test(earlier, saw_any)) {
            return 1;
        }
    }
    return 0;
}

/** Fills who with the providers that pass test, of `only` when it is not NULL; 0 when memory runs out. */
static int find(const cJSON *plan, int saw_any, const cJSON *only, provider_test test, blamed *who) {
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        const char *id = text_of(provider, "id");
        if (!test(provider, saw_any) || (only != NULL && !routing_is_listed(only, id)) || is_named_before(plan, provider, saw_any, test)) {
            continue;
        }
        if (!append(&who->names, routing_formatted("%s", id))) {
            return 0;
        }
        who->reason = who->count == 0 ? text_of(provider, "reason") : NULL;
        who->count++;
    }
    return 1;
}

/** Has the verdict blame the providers the user switched off, when there are any; 0 when memory runs out. */
static int blame_switched_off(const cJSON *plan, int saw_any, const cJSON *only, routing_plan_verdict *verdict) {
    blamed who = {NULL, 0, NULL};
    if (!find(plan, saw_any, only, is_switched_off, &who)) {
        return 0;
    }
    verdict->switched_off = who.count;
    if (who.count > 0) {
        verdict->wrong = routing_formatted("the provider%s %s %s switched off", who.count == 1 ? "" : "s", who.names,
                                           who.count == 1 ? "is" : "are");
    }
    spisor_memory_release(who.names);
    return who.count == 0 || verdict->wrong != NULL;
}

/** Has the verdict blame the providers that pass test, when there are any; 0 when memory runs out. */
static int blame(const cJSON *plan, int saw_any, const cJSON *only, provider_test test, const char *how,
                 routing_plan_verdict *verdict) {
    blamed who = {NULL, 0, NULL};
    if (!find(plan, saw_any, only, test, &who)) {
        return 0;
    }
    if (who.count > 0) {
        verdict->wrong = routing_formatted("the provider%s %s %s not %s%s%s", who.count == 1 ? "" : "s", who.names,
                                           who.count == 1 ? "is" : "are", how, who.reason == NULL ? "" : ", as ",
                                           who.reason == NULL ? "" : who.reason);
    }
    spisor_memory_release(who.names);
    return who.count == 0 || verdict->wrong != NULL;
}

static int blame_the_unknown(const cJSON *plan, routing_plan_verdict *verdict) {
    const char *fix = text_of(plan, "unknownFix");
    verdict->wrong =
        routing_formatted("it cannot be told which providers this session has, as %s", text_of(plan, "unknown"));
    verdict->way_out = fix == NULL ? ROUTING_START_AGAIN : fix;
    return verdict->wrong != NULL;
}

int routing_plan_switched_off(const cJSON *plan, const cJSON *names) {
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (is_switched_off(provider, 0) && routing_is_listed(names, text_of(provider, "id"))) {
            return 1;
        }
    }
    return 0;
}

int routing_plan_holds(const cJSON *plan, const cJSON *names) {
    return holds_any(plan, names);
}

int routing_plan_judge(const cJSON *plan, int saw_any, const cJSON *absent, routing_plan_verdict *verdict) {
    const cJSON *only = holds_any(plan, absent) ? absent : NULL;
    int is_anybody_blamed = cJSON_GetArraySize(absent) > 0;
    *verdict = (routing_plan_verdict){NULL, "try again shortly", 1, 0};
    if (!blame(plan, saw_any, only, may_come, "there yet", verdict)) {
        return 0;
    }
    if (verdict->wrong != NULL) {
        return 1;
    }
    *verdict = (routing_plan_verdict){NULL, ROUTING_START_AGAIN, 0, 0};
    if (!blame_switched_off(plan, saw_any, only, verdict)) {
        return 0;
    }
    if (verdict->wrong != NULL) {
        return 1;
    }
    if (text_of(plan, "unknown") != NULL) {
        return is_anybody_blamed || saw_any || blame_the_unknown(plan, verdict);
    }
    return (is_anybody_blamed && only == NULL) || blame(plan, saw_any, only, will_not_come, "running", verdict);
}

char *routing_plan_of_next(const cJSON *plan) {
    char *names = NULL;
    const cJSON *provider = NULL;
    cJSON_ArrayForEach(provider, planned_of(plan)) {
        if (is_of_next(provider, 0)) {
            if (!append(&names, routing_formatted("%s", text_of(provider, "id")))) {
                return NULL;
            }
        }
    }
    char *added = names == NULL ? routing_formatted("%s", "") : routing_formatted(", or " ROUTING_START_AGAIN " to use %s", names);
    spisor_memory_release(names);
    return added;
}

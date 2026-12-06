#include <stdio.h>
#include <string.h>

#include "gemini_codec.h"
#include "wire_read.h"

/** A function call met while planning: its name, its id, and whether a response answered it. */
typedef struct planned_call {
    const char *name;
    const char *id;
    int answered;
} planned_call;

/** What planning holds: every id the body or the plan spells, every call by content, and the ids planned. */
typedef struct id_planning {
    wire_reader *reader;
    const char **taken;
    size_t taken_count;
    size_t taken_capacity;
    planned_call *calls;
    size_t call_count;
    size_t *content_first_call;
    gemini_id_plan *plan;
    size_t capacity;
} id_planning;

static int is_taken(const id_planning *planning, const char *id) {
    for (size_t index = 0; index < planning->taken_count; index++) {
        if (strcmp(planning->taken[index], id) == 0) {
            return 1;
        }
    }
    return 0;
}

static void take(id_planning *planning, const char *id) {
    if (id != NULL && planning->taken_count < planning->taken_capacity) {
        planning->taken[planning->taken_count++] = id;
    }
}

/** The first `<name>#<ordinal>` from 1 that no id of the body or the plan spells, now taken; NULL out of memory. */
static const char *fresh_id(id_planning *planning, const char *name) {
    size_t length = strlen(name) + 2 + 20;
    char *id = wire_take(planning->reader, length + 1, 1);
    if (id == NULL) {
        return NULL;
    }
    unsigned long long ordinal = 0;
    do {
        snprintf(id, length + 1, "%s#%llu", name, ++ordinal);
    } while (is_taken(planning, id));
    take(planning, id);
    return id;
}

static const char *id_of(const cJSON *part, const char *key) {
    return wire_string(wire_member(wire_member(part, key), "id"));
}

static const char *name_of(const cJSON *part, const char *key) {
    return wire_string_or_empty(wire_member(wire_member(part, key), "name"));
}

static void plan_id(id_planning *planning, const char *id) {
    if (planning->plan->count < planning->capacity) {
        planning->plan->ids[planning->plan->count++] = id;
    }
}

/** Takes every id the body spells, so no planned id equals one. */
static void take_body_ids(id_planning *planning, const cJSON *const *contents, size_t content_count) {
    for (size_t content = 0; content < content_count; content++) {
        const cJSON *part = NULL;
        cJSON_ArrayForEach(part, wire_list(wire_member(contents[content], "parts"))) {
            gemini_part_kind kind = gemini_part_kind_of(part);
            if (kind == GEMINI_PART_FUNCTION_CALL) {
                take(planning, id_of(part, "functionCall"));
            } else if (kind == GEMINI_PART_FUNCTION_RESPONSE) {
                take(planning, id_of(part, "functionResponse"));
            }
        }
    }
}

static int is_model(const cJSON *content) {
    const char *role = wire_string(wire_member(content, "role"));
    return role != NULL && strcmp(role, "model") == 0;
}

/** The unanswered call of `name` in the nearest model content before `content`, answered now; NULL for none. */
static planned_call *unanswered_call(id_planning *planning, const cJSON *const *contents, size_t content,
                                     const char *name) {
    size_t model = content;
    while (model > 0 && !is_model(contents[model - 1])) {
        model--;
    }
    if (model == 0) {
        return NULL;
    }
    for (size_t index = planning->content_first_call[model - 1]; index < planning->content_first_call[model];
         index++) {
        planned_call *call = &planning->calls[index];
        if (!call->answered && strcmp(call->name, name) == 0) {
            call->answered = 1;
            return call;
        }
    }
    return NULL;
}

static void answer_by_id(id_planning *planning, const char *id) {
    for (size_t index = 0; index < planning->call_count; index++) {
        if (strcmp(planning->calls[index].id, id) == 0) {
            planning->calls[index].answered = 1;
        }
    }
}

static void plan_call(id_planning *planning, const cJSON *part) {
    const char *id = id_of(part, "functionCall");
    const char *name = name_of(part, "functionCall");
    const char *given = id != NULL ? id : fresh_id(planning, name);
    if (given == NULL || planning->call_count == planning->capacity) {
        return;
    }
    planning->calls[planning->call_count++] = (planned_call){name, given, 0};
    if (id == NULL) {
        plan_id(planning, given);
    }
}

static void plan_response(id_planning *planning, const cJSON *const *contents, size_t content, const cJSON *part) {
    const char *id = id_of(part, "functionResponse");
    if (id != NULL) {
        answer_by_id(planning, id);
        return;
    }
    const char *name = name_of(part, "functionResponse");
    planned_call *call = unanswered_call(planning, contents, content, name);
    const char *given = call != NULL ? call->id : fresh_id(planning, name);
    if (given != NULL) {
        plan_id(planning, given);
    }
}

static void plan_contents(id_planning *planning, const cJSON *const *contents, size_t content_count) {
    for (size_t content = 0; content < content_count; content++) {
        planning->content_first_call[content] = planning->call_count;
        const cJSON *part = NULL;
        cJSON_ArrayForEach(part, wire_list(wire_member(contents[content], "parts"))) {
            gemini_part_kind kind = gemini_part_kind_of(part);
            if (kind == GEMINI_PART_FUNCTION_CALL) {
                plan_call(planning, part);
            } else if (kind == GEMINI_PART_FUNCTION_RESPONSE) {
                plan_response(planning, contents, content, part);
            }
        }
    }
    planning->content_first_call[content_count] = planning->call_count;
}

static void plan_ids(wire_reader *reader, const cJSON *const *contents, size_t content_count, gemini_id_plan *plan) {
    memset(plan, 0, sizeof *plan);
    size_t parts = 0;
    for (size_t content = 0; content < content_count; content++) {
        parts += (size_t)cJSON_GetArraySize(wire_list(wire_member(contents[content], "parts")));
    }
    id_planning planning = {reader, NULL, 0, 0, NULL, 0, NULL, plan, 0};
    planning.taken = wire_take(reader, parts * 2, sizeof *planning.taken);
    planning.calls = wire_take(reader, parts, sizeof *planning.calls);
    planning.content_first_call = wire_take(reader, content_count + 1, sizeof *planning.content_first_call);
    plan->ids = wire_take(reader, parts, sizeof *plan->ids);
    if (parts == 0 || planning.taken == NULL || planning.calls == NULL || planning.content_first_call == NULL ||
        plan->ids == NULL) {
        return;
    }
    planning.capacity = parts;
    planning.taken_capacity = parts * 2;
    take_body_ids(&planning, contents, content_count);
    plan_contents(&planning, contents, content_count);
}

void gemini_plan_request_ids(wire_reader *reader, const cJSON *contents, gemini_id_plan *plan) {
    size_t count = (size_t)cJSON_GetArraySize(contents);
    const cJSON **items = wire_take(reader, count, sizeof *items);
    size_t objects = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, contents) {
        if (items != NULL && cJSON_IsObject(item)) {
            items[objects++] = item;
        }
    }
    plan_ids(reader, items, objects, plan);
}

void gemini_plan_content_ids(wire_reader *reader, const cJSON *content, gemini_id_plan *plan) {
    const cJSON *contents[] = {content};
    plan_ids(reader, contents, content == NULL ? 0 : 1, plan);
}

const char *gemini_planned_id(gemini_id_plan *plan) {
    return plan == NULL || plan->next >= plan->count ? NULL : plan->ids[plan->next++];
}

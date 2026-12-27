#include "pages/flow.h"

#include <string.h>

#include "definition_support.h"
#include "pages/declared.h"
#include "pages/jobs.h"
#include "spisor/allocation.h"

static const cJSON *inputs_of(const pages_flow *flow) {
    return cJSON_GetObjectItemCaseSensitive(flow->action, "inputs");
}

static const char *asked_input(const pages_flow *flow) {
    return declared_text(flow->asked, "input");
}

/** Whether the item or the entry it begins with gives the input, so nobody is asked for it. */
static int is_filled_in(const pages_flow *flow, const char *name) {
    const char *of_item = declared_text(flow->action, "item");
    const char *of_entry = declared_text(cJSON_GetObjectItemCaseSensitive(flow->action, "ready"), "input");
    return (flow->item != NULL && of_item != NULL && strcmp(of_item, name) == 0) ||
           (flow->picked != NULL && ((of_entry != NULL && strcmp(of_entry, name) == 0) ||
                                     !declared_leaves_open(flow->picked, name)));
}

int flow_asks(const pages_flow *flow, const cJSON *input) {
    return flow->asked != NULL ? strcmp(asked_input(flow), input->string) == 0
                               : !declared_is_set(input, "asked") && !is_filled_in(flow, input->string);
}

static int is_needed(const pages_flow *flow, const cJSON *input) {
    return flow->asked != NULL || !declared_is_set(input, "optional");
}

static int lacks_something(const pages_flow *flow) {
    const cJSON *input = NULL;
    cJSON_ArrayForEach(input, inputs_of(flow)) {
        if (flow_asks(flow, input) && is_needed(flow, input) && flow_given_for(flow, input->string) == NULL) {
            return 1;
        }
    }
    return 0;
}

static int changes_a_setting(const pages_flow *flow) {
    return cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(flow->action, "setting"));
}

static int waits_for_a_yes(const pages_flow *flow) {
    int asks_first = declared_text(flow->action, "confirm") != NULL && !flow->is_confirmed;
    int reaches_more = flow->reach != NULL && (flow->approved == NULL || strcmp(flow->approved, flow->reach) != 0);
    return asks_first || reaches_more;
}

static void take_problem(pages_state *pages, char *problem) {
    spisor_memory_release(pages->flow->problem);
    pages->flow->problem = problem;
    pages->is_short |= problem == NULL;
}

static void start(pages_state *pages, int (*job)(pages_state *pages)) {
    if (job(pages)) {
        pages->flow->phase = FLOW_RUNNING;
    } else {
        flow_failed(pages, NULL);
    }
}

/**
 * Takes the flow as far as it goes by itself: to its question, to the form of what it lacks, or to its run, since the
 * answer of an action whose inputs may all be left out asks for what it then lacks.
 */
static void go_on(pages_state *pages) {
    pages_flow *flow = pages->flow;
    if (!changes_a_setting(flow) && waits_for_a_yes(flow)) {
        flow->phase = FLOW_QUESTION;
    } else if (lacks_something(flow) || (flow->picked != NULL && !flow->is_sent)) {
        flow->phase = FLOW_FORM;
    } else if (changes_a_setting(flow) && !flow->is_reach_known) {
        start(pages, jobs_ask_reach);
    } else if (waits_for_a_yes(flow)) {
        flow->phase = FLOW_QUESTION;
    } else {
        start(pages, jobs_run);
    }
}

static int fill(pages_flow *flow, const connector *of, const cJSON *action, const cJSON *item, const cJSON *entry) {
    const char *of_item = declared_text(action, "item");
    const char *of_entry = declared_text(cJSON_GetObjectItemCaseSensitive(action, "ready"), "input");
    flow->plugin = spisor_memory_duplicate_text(of->id);
    flow->action = cJSON_Duplicate(action, 1);
    flow->item = item == NULL ? NULL : cJSON_Duplicate(item, 1);
    flow->picked = entry == NULL ? NULL : cJSON_Duplicate(entry, 1);
    return flow->plugin != NULL && flow->action != NULL && (item == NULL || flow->item != NULL) &&
           (entry == NULL || flow->picked != NULL) &&
           (item == NULL || of_item == NULL || flow_put(flow, of_item, declared_text(item, "id"), NULL)) &&
           (entry == NULL || of_entry == NULL || flow_put(flow, of_entry, declared_text(entry, "id"), NULL));
}

int flow_begin(pages_state *pages, const connector *of, const char *id, const cJSON *item, const cJSON *entry) {
    const cJSON *action = declared_action(of->manifest, id);
    if (action == NULL || pages->flow != NULL) {
        return 0;
    }
    pages_flow *flow = spisor_memory_allocate_zeroed(1, sizeof *flow);
    if (flow == NULL || !fill(flow, of, action, item, entry)) {
        flow_free(flow);
        pages->is_short = 1;
        return 0;
    }
    pages->flow = flow;
    return 1;
}

void flow_open(pages_state *pages) {
    if (pages->flow != NULL && pages->flow->phase == FLOW_NEW) {
        go_on(pages);
    }
}

static void forget_reach(pages_flow *flow) {
    spisor_memory_release(flow->reach);
    flow->reach = NULL;
    flow->is_reach_known = 0;
}

void flow_send(pages_state *pages) {
    pages_flow *flow = pages->flow;
    if (flow->has_lost) {
        flow->has_lost = 0;
        pages->is_short = 1;
        return;
    }
    flow->is_sent = 1;
    spisor_memory_release(flow->problem);
    flow->problem = NULL;
    forget_reach(flow);
    go_on(pages);
}

void flow_agree(pages_state *pages) {
    pages_flow *flow = pages->flow;
    char *approved = flow->reach == NULL ? NULL : spisor_memory_duplicate_text(flow->reach);
    if (flow->reach != NULL && approved == NULL) {
        pages->is_short = 1;
        return;
    }
    spisor_memory_release(flow->approved);
    flow->approved = approved;
    flow->is_confirmed = 1;
    go_on(pages);
}

int flow_takes_several(const pages_flow *flow) {
    const char *type = declared_text(cJSON_GetObjectItemCaseSensitive(inputs_of(flow), asked_input(flow)), "type");
    return type != NULL && strcmp(type, "list") == 0;
}

static const cJSON *choices_of(const pages_flow *flow) {
    return cJSON_GetObjectItemCaseSensitive(flow->asked, "choices");
}

void flow_take(pages_state *pages, size_t choice) {
    pages_flow *flow = pages->flow;
    const cJSON *taken = cJSON_GetArrayItem(choices_of(flow), (int)choice);
    if (taken == NULL) {
        return;
    }
    if (flow_takes_several(flow)) {
        flow->taken[choice] = !flow->taken[choice];
    } else if (flow_put(flow, asked_input(flow), NULL, cJSON_GetObjectItemCaseSensitive(taken, "value"))) {
        flow_send(pages);
    } else {
        pages->is_short = 1;
    }
}

void flow_go_on_with_taken(pages_state *pages) {
    pages_flow *flow = pages->flow;
    const cJSON *choice = NULL;
    size_t index = 0;
    cJSON *values = cJSON_CreateArray();
    int is_whole = values != NULL;
    cJSON_ArrayForEach(choice, choices_of(flow)) {
        if (is_whole && flow->taken[index]) {
            is_whole = cJSON_AddItemToArray(values, cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(choice, "value"), 1));
        }
        index++;
    }
    if (is_whole && cJSON_GetArraySize(values) == 0) {
        take_problem(pages, state_joined("Choose at least one.", NULL));
    } else if (is_whole && flow_put(flow, asked_input(flow), NULL, values)) {
        flow_send(pages);
    } else {
        pages->is_short = 1;
    }
    forebay_delete_overwritten(values);
}

void flow_type_instead(pages_state *pages) {
    flow_take_back(pages->flow, asked_input(pages->flow));
    spisor_memory_release(pages->flow->taken);
    pages->flow->taken = NULL;
    pages->flow->phase = FLOW_FORM;
}

static int is_choice(const cJSON *choice) {
    return declared_text(choice, "label") != NULL && cJSON_GetObjectItemCaseSensitive(choice, "value") != NULL;
}

/** Keeps only the choices that say what they are; 0 when memory runs out. */
static int offer_choices(pages_flow *flow) {
    cJSON *choices = cJSON_GetObjectItemCaseSensitive(flow->asked, "choices");
    size_t count = 0;
    for (cJSON *choice = cJSON_IsArray(choices) ? choices->child : NULL; choice != NULL;) {
        cJSON *next = choice->next;
        if (is_choice(choice)) {
            count++;
        } else {
            forebay_delete_overwritten(cJSON_DetachItemViaPointer(choices, choice));
        }
        choice = next;
    }
    spisor_memory_release(flow->taken);
    flow->taken = count == 0 ? NULL : spisor_memory_allocate_zeroed(count, sizeof *flow->taken);
    for (size_t index = 0; flow->taken != NULL && index < count; index++) {
        flow->taken[index] = declared_is_set(cJSON_GetArrayItem(choices, (int)index), "marked");
    }
    return count == 0 || flow->taken != NULL;
}

static void ask_back(pages_state *pages, const cJSON *ask) {
    pages_flow *flow = pages->flow;
    const char *input = declared_text(ask, "input");
    if (input == NULL || cJSON_GetObjectItemCaseSensitive(inputs_of(flow), input) == NULL) {
        flow_failed(pages, "its plugin asks for something it does not declare, so this page cannot give it");
        return;
    }
    cJSON *asked = cJSON_Duplicate(ask, 1);
    if (asked == NULL) {
        flow_failed(pages, NULL);
        return;
    }
    forebay_delete_overwritten(flow->asked);
    flow->asked = asked;
    flow_take_back(flow, asked_input(flow));
    flow->is_sent = 0;
    forget_reach(flow);
    if (!offer_choices(flow)) {
        flow_failed(pages, NULL);
        return;
    }
    flow->phase = flow->taken != NULL ? FLOW_CHOICES : FLOW_FORM;
}

static const char *called(const pages_flow *flow) {
    const char *picked = declared_text(flow->picked, "label");
    return picked != NULL ? picked : declared_label(flow->action);
}

void flow_answered(pages_state *pages, const cJSON *answer) {
    pages_flow *flow = pages->flow;
    const cJSON *ask = cJSON_GetObjectItemCaseSensitive(answer, "ask");
    if (cJSON_IsObject(ask)) {
        ask_back(pages, ask);
        return;
    }
    const char *said = declared_text(answer, "said");
    char *shown = said == NULL ? NULL : flow_without_secrets(flow, said);
    flow->phase = FLOW_OVER;
    state_notice(pages, shown == NULL ? state_joined(called(flow), ": done", NULL)
                                      : state_joined(called(flow), ": done. ", shown, NULL), ROLE_SUCCESS);
    spisor_memory_release(shown);
}

static int has_a_form(const pages_flow *flow) {
    const cJSON *input = NULL;
    cJSON_ArrayForEach(input, inputs_of(flow)) {
        if (flow_asks(flow, input)) {
            return 1;
        }
    }
    return flow->picked != NULL;
}

void flow_failed(pages_state *pages, const char *why) {
    pages_flow *flow = pages->flow;
    char *shown = why == NULL ? NULL : flow_without_secrets(flow, why);
    if (has_a_form(flow)) {
        flow->phase = flow->taken != NULL ? FLOW_CHOICES : FLOW_FORM;
        flow->is_sent = 0;
        forget_reach(flow);
        take_problem(pages, shown);
        return;
    }
    flow->phase = FLOW_OVER;
    state_notice(pages, shown == NULL ? NULL : state_joined(called(flow), ": ", shown, NULL), ROLE_DANGER);
    spisor_memory_release(shown);
}

void flow_stopped(pages_state *pages) {
    if (pages->flow != NULL) {
        pages->flow->phase = FLOW_OVER;
    }
    state_notice(pages, state_joined("Stopped before it finished.", NULL), ROLE_WARNING);
}

void flow_reaches(pages_state *pages, char *reach, int adds) {
    forget_reach(pages->flow);
    pages->flow->is_reach_known = 1;
    pages->flow->reach = reach;
    pages->flow->adds_reach = adds;
    go_on(pages);
}

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pages/declared.h"
#include "pages/flow.h"
#include "pages/jobs.h"
#include "pages/page.h"
#include "pages/standing.h"
#include "spisor/allocation.h"

#define NO_ROW "no"
#define YES_ROW "yes"
#define SEND_ROW "send"
#define TYPE_ROW "type"
#define CHOICE_ROW "choice/"

/** What comes from the connector's answer, without what the user gave as a secret should it stand in there. */
static const char *safe(sheet *sheet, const pages_flow *flow, const char *text) {
    char *kept = text == NULL ? NULL : flow_without_secrets(flow, text);
    const char *shown = sheet_copy(sheet, kept);
    sheet->failed |= text != NULL && kept == NULL;
    spisor_memory_release(kept);
    return shown;
}

static void tell_reach(sheet *sheet, const pages_flow *flow) {
    if (flow->reach != NULL) {
        const char *change = flow->adds_reach ? "send requests to:" : "no longer reach:";
        sheet_text(sheet, sheet_joined(sheet, "Its plugin may then ", change, NULL), ROLE_TEXT);
        sheet_text(sheet, flow->reach, ROLE_ACCENT);
    }
}

static void tell_question(sheet *sheet, const pages_flow *flow) {
    const char *question = declared_text(flow->action, "confirm");
    const char *label = declared_label(flow->action);
    sheet_text(sheet, question != NULL && !flow->is_confirmed ? question : sheet_joined(sheet, label, "?", NULL), ROLE_TEXT);
    tell_reach(sheet, flow);
    sheet_heading(sheet, "");
    sheet_row(sheet, NO_ROW, "No");
    sheet_row(sheet, YES_ROW, sheet_joined(sheet, "Yes: ", label, NULL));
    sheet_stand(sheet, NO_ROW);
}

static void tell_picked(sheet *sheet, const pages_flow *flow) {
    const cJSON *note = NULL;
    const cJSON *link = cJSON_GetObjectItemCaseSensitive(flow->picked, "link");
    const char *url = declared_text(link, "url");
    const char *label = declared_text(link, "label");
    cJSON_ArrayForEach(note, cJSON_GetObjectItemCaseSensitive(flow->picked, "notes")) {
        if (cJSON_IsString(note)) {
            sheet_text(sheet, note->valuestring, ROLE_TEXT);
        }
    }
    if (url != NULL) {
        sheet_text(sheet, label == NULL ? url : sheet_joined(sheet, label, ": ", url, NULL), ROLE_ACCENT);
    }
}

static void tell_asked(sheet *sheet, const pages_flow *flow) {
    const char *say = declared_text(flow->asked, "say");
    const char *url = declared_text(flow->asked, "url");
    if (say != NULL) {
        sheet_text(sheet, safe(sheet, flow, say), ROLE_TEXT);
    }
    if (url != NULL) {
        sheet_text(sheet, safe(sheet, flow, url), ROLE_ACCENT);
    }
}

static sheet_field_kind kind_of(const cJSON *input) {
    const char *type = declared_text(input, "type");
    return type != NULL && strcmp(type, "secret") == 0 ? FIELD_SECRET
           : type != NULL && strcmp(type, "choice") == 0 ? FIELD_CHOICE
                                                         : FIELD_TEXT;
}

static void tell_field(sheet *sheet, const pages_flow *flow, const cJSON *input) {
    const flow_given *given = flow_given_for(flow, input->string);
    const char *label = declared_text(input, "label");
    const char *help = declared_text(input, "help");
    int is_optional = flow->asked == NULL && declared_is_set(input, "optional");
    sheet_part *field = sheet_field(sheet, input->string, label == NULL ? input->string : label, kind_of(input));
    if (field == NULL) {
        return;
    }
    if (field->field == FIELD_SECRET) {
        field->is_held = given != NULL;
    } else {
        field->value = given == NULL ? NULL : sheet_copy(sheet, given->text);
    }
    field->choices = cJSON_GetObjectItemCaseSensitive(input, "choices");
    if (is_optional) {
        field->help = help == NULL ? "may be left empty" : sheet_joined(sheet, help, "; may be left empty", NULL);
    } else {
        field->help = sheet_copy(sheet, help);
    }
    field->problem = flow->is_sent && given == NULL && !is_optional ? "This is still empty." : NULL;
}

static void tell_form(sheet *sheet, const pages_flow *flow) {
    const cJSON *input = NULL;
    tell_picked(sheet, flow);
    tell_asked(sheet, flow);
    cJSON_ArrayForEach(input, cJSON_GetObjectItemCaseSensitive(flow->action, "inputs")) {
        if (flow_asks(flow, input)) {
            tell_field(sheet, flow, input);
        }
    }
    sheet_heading(sheet, "");
    sheet_row(sheet, SEND_ROW, flow->asked == NULL ? declared_label(flow->action) : "Go on");
}

static void tell_choices(sheet *sheet, const pages_flow *flow) {
    const cJSON *choice = NULL;
    size_t index = 0;
    int several = flow_takes_several(flow);
    char id[48];
    tell_asked(sheet, flow);
    sheet_column(sheet, "", 0, 0);
    sheet_column(sheet, "", 0, 0);
    if (several) {
        sheet_row(sheet, SEND_ROW, "Go on with those taken");
        sheet_row(sheet, TYPE_ROW, "Type them instead");
    }
    cJSON_ArrayForEach(choice, cJSON_GetObjectItemCaseSensitive(flow->asked, "choices")) {
        const char *said = declared_text(choice, "said");
        snprintf(id, sizeof id, CHOICE_ROW "%zu", index);
        const char *label = safe(sheet, flow, declared_text(choice, "label"));
        const char *mark = !several ? "" : flow->taken[index] ? "[x] " : "[ ] ";
        sheet_part *row = sheet_row(sheet, id, sheet_joined(sheet, mark, label, NULL));
        sheet_cell_add(sheet, row, said == NULL ? "" : safe(sheet, flow, said), ROLE_MUTED);
        index++;
    }
    sheet_search(sheet, "choices");
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    pages_flow *flow = pages->flow;
    (void)rest;
    flow_open(pages);
    if (flow == NULL || flow->phase == FLOW_OVER) {
        sheet_title(sheet, "Done");
        sheet_back(sheet);
        return;
    }
    const char *picked = declared_text(flow->picked, "label");
    sheet_title(sheet, picked != NULL ? picked : declared_label(flow->action));
    if (flow->item != NULL) {
        sheet_text(sheet, standing_name(flow->item), ROLE_MUTED);
    }
    if (flow->phase == FLOW_QUESTION) {
        tell_question(sheet, flow);
    } else if (flow->phase == FLOW_FORM) {
        tell_form(sheet, flow);
    } else if (flow->phase == FLOW_CHOICES) {
        tell_choices(sheet, flow);
    } else {
        sheet_text(sheet, "Running. Leaving this page stops it.", ROLE_MUTED);
    }
    if (flow->problem != NULL) {
        sheet_status(sheet, flow->problem, ROLE_DANGER);
    }
}

static void chosen_in_choices(pages_state *pages, const char *row) {
    const char *choice = page_after(row, CHOICE_ROW);
    if (choice != NULL) {
        flow_take(pages, (size_t)strtoul(choice, NULL, 10));
    } else if (flow_takes_several(pages->flow) && strcmp(row, SEND_ROW) == 0) {
        flow_go_on_with_taken(pages);
    } else if (flow_takes_several(pages->flow) && strcmp(row, TYPE_ROW) == 0) {
        flow_type_instead(pages);
    }
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    pages_flow *flow = pages->flow;
    (void)rest;
    if (flow == NULL) {
        return;
    }
    if (flow->phase == FLOW_CHOICES) {
        chosen_in_choices(pages, row);
    } else if (flow->phase == FLOW_FORM && strcmp(row, SEND_ROW) == 0) {
        flow_send(pages);
    } else if (flow->phase == FLOW_QUESTION && strcmp(row, YES_ROW) == 0) {
        flow_agree(pages);
    } else if (flow->phase == FLOW_QUESTION && strcmp(row, NO_ROW) == 0) {
        sheet_back(sheet);
    }
}

static void filled(pages_state *pages, const char *field, const char *value) {
    if (pages->flow != NULL && pages->flow->phase == FLOW_FORM && !flow_give(pages->flow, field, value)) {
        pages->is_short = 1;
    }
}

static void left(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    pages_flow *flow = pages->flow;
    unsigned running = flow != NULL && flow->phase == FLOW_RUNNING ? flow->round : 0;
    pages->flow = NULL;
    spisor_mutex_unlock(&pages->mutex);
    flow_free(flow);
    if (running != 0) {
        jobs_stop(pages, running);
    }
}

const page_kind ACTION_PAGE = {ACTION_PAGE_NAME, tell, chosen, filled, left};

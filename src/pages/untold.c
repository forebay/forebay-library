#include "pages/untold.h"

#include <string.h>

#include "pages/declared.h"
#include "pages/untold_file.h"
#include "pages/untold_run.h"
#include "spisor/allocation.h"

#define MEMORY_RAN_OUT "memory ran out, so look whether it was done"

static const char *between(const char *before) {
    size_t length = before == NULL ? 0 : strlen(before);
    return length == 0 ? "" : strchr(".!?", before[length - 1]) != NULL ? " " : ". ";
}

/** The text behind the one before it, NULL for none; NULL when memory runs out. */
static char *behind(const char *before, const char *text) {
    return state_joined(before == NULL ? "" : before, between(before), text, NULL);
}

static sheet_role graver(sheet_role one, sheet_role other) {
    return one == ROLE_DANGER || other == ROLE_DANGER ? ROLE_DANGER : ROLE_WARNING;
}

/** Adds the text, NULL as memory running out leaves it; 0 when it could not be. */
static int add_text(pages_state *pages, const char *text, sheet_role role) {
    untold_drop_told(pages);
    char *whole = text == NULL ? NULL : behind(pages->untold, text);
    if (whole == NULL) {
        return 0;
    }
    pages->untold_role = pages->untold == NULL ? role : graver(pages->untold_role, role);
    spisor_memory_release(pages->untold);
    pages->untold = whole;
    return 1;
}

/** Adds the run, taken over, NULL as memory running out leaves it. */
static void add_run(pages_state *pages, cJSON *run) {
    if (pages->untold_runs == NULL) {
        pages->untold_runs = cJSON_CreateArray();
    }
    if (run == NULL || !cJSON_AddItemToArray(pages->untold_runs, run)) {
        cJSON_Delete(run);
        pages->has_unnamed_run = 1;
    }
}

/** Takes the text and the run over. */
static void add(pages_state *pages, char *text, sheet_role role, cJSON *run) {
    if (!add_text(pages, text, role)) {
        pages->has_unnamed_untold = 1;
    }
    spisor_memory_release(text);
    add_run(pages, run);
}

/** What the plugin said, `before` it naming the action; NULL when memory runs out. */
static char *said_by(const pages_flow *flow, const char *opening, const char *before, const char *said) {
    char *shown = flow_without_secrets(flow, said);
    char *text = shown == NULL ? NULL : state_joined(opening, flow_called(flow), before, shown, NULL);
    spisor_memory_release(shown);
    return text;
}

static cJSON *run_of(const pages_state *pages, const pages_flow *flow, const job_outcome *outcome) {
    return untold_run_of(pages, flow->plugin, flow->action->string, outcome);
}

typedef struct words {
    /** NULL when memory ran out. */
    char *text;
    sheet_role role;
} words;

/** What an answer or the question in it says, NULL for nothing. */
static const char *said_in(const cJSON *answer) {
    const cJSON *ask = cJSON_GetObjectItemCaseSensitive(answer, "ask");
    return ask == NULL ? flow_said(answer) : declared_text(ask, "say");
}

/** 0 for an answer that leaves nothing to say. */
static int words_of_answer(const pages_flow *flow, const cJSON *answer, const char *opening, words *made) {
    const cJSON *ask = cJSON_GetObjectItemCaseSensitive(answer, "ask");
    const char *said = said_in(answer);
    if (ask != NULL) {
        *made = (words){said == NULL ? NULL : said_by(flow, "", " was left with a question: ", said), ROLE_WARNING};
        return said != NULL;
    }
    *made = (words){said == NULL ? state_joined(opening, flow_called(flow), ": done", NULL) : said_by(flow, opening, ": ", said),
                    ROLE_WARNING};
    return 1;
}

static int words_of(const pages_flow *flow, const job_outcome *outcome, const char *opening, words *made) {
    if (outcome->is_answered) {
        return words_of_answer(flow, outcome->answer, opening, made);
    }
    int is_lost = outcome->failure == NULL;
    *made = (words){said_by(flow, "", ": ", is_lost ? MEMORY_RAN_OUT : outcome->failure),
                    outcome->is_stopped && !is_lost ? ROLE_WARNING : ROLE_DANGER};
    return 1;
}

void untold_add(pages_state *pages, const pages_flow *flow, const job_outcome *outcome) {
    words made = {NULL, ROLE_WARNING};
    if (outcome->is_stopped && !outcome->is_run) {
        if (!pages->is_ending) {
            add(pages, state_joined("Stopped before it finished.", NULL), ROLE_WARNING, run_of(pages, flow, outcome));
        }
    } else if (words_of(flow, outcome, "It was done already when it was to be stopped. ", &made)) {
        add(pages, made.text, made.role, run_of(pages, flow, outcome));
    }
}

void untold_add_listing(pages_state *pages, const pages_job *job, const char *name, const job_outcome *outcome) {
    const char *said = outcome->is_answered                           ? said_in(outcome->answer)
                       : outcome->is_stopped && !pages->is_ending ? outcome->failure
                                                                      : NULL;
    if (said != NULL) {
        add(pages, state_joined(name, ": ", said, NULL), ROLE_WARNING, untold_run_of(pages, job->plugin, job->action, outcome));
    }
}

static void forget_undrawn(pages_state *pages) {
    spisor_memory_release(pages->undrawn);
    pages->undrawn = NULL;
    cJSON_Delete(pages->undrawn_run);
    pages->undrawn_run = NULL;
    pages->has_undrawn = 0;
}

void untold_await_drawing(pages_state *pages, const pages_flow *flow, const job_outcome *outcome) {
    words made = {NULL, ROLE_WARNING};
    untold_add_undrawn(pages);
    pages->has_undrawn = words_of(flow, outcome, "", &made);
    pages->undrawn = made.text;
    pages->undrawn_role = made.role;
    pages->undrawn_run = pages->has_undrawn ? run_of(pages, flow, outcome) : NULL;
}

void untold_add_undrawn(pages_state *pages) {
    if (pages->has_undrawn) {
        char *text = pages->undrawn;
        cJSON *run = pages->undrawn_run;
        pages->undrawn = NULL;
        pages->undrawn_run = NULL;
        pages->has_undrawn = 0;
        add(pages, text, pages->undrawn_role, run);
    }
}

void untold_note_drawn(pages_state *pages, const sheet *sheet) {
    if (!sheet->failed && sheet->move_count == 0) {
        pages->is_untold_told = pages->untold != NULL || pages->has_unnamed_untold;
        pages->is_kept_told = pages->is_kept_told || pages->untold_kept != NULL;
        forget_undrawn(pages);
    }
}

int untold_tell(pages_state *pages, sheet *sheet, const char *notice, sheet_role role) {
    const char *parts[] = {notice, pages->untold, pages->has_unnamed_untold ? UNTOLD_UNNAMED : NULL};
    const char *whole = NULL;
    if (pages->untold == NULL && !pages->has_unnamed_untold) {
        return 0;
    }
    for (size_t index = 0; index < sizeof parts / sizeof *parts; index++) {
        if (parts[index] != NULL) {
            whole = whole == NULL ? parts[index] : sheet_joined(sheet, whole, between(whole), parts[index], NULL);
        }
    }
    sheet_role own = pages->has_unnamed_untold ? ROLE_DANGER : pages->untold_role;
    sheet_status(sheet, whole, notice == NULL ? own : graver(role, own));
    return 1;
}

static void forget_untold(pages_state *pages) {
    spisor_memory_release(pages->untold);
    pages->untold = NULL;
    pages->has_unnamed_untold = 0;
    pages->is_untold_told = 0;
    cJSON_Delete(pages->untold_runs);
    pages->untold_runs = NULL;
    pages->has_unnamed_run = 0;
}

void untold_drop_told(pages_state *pages) {
    if (pages->is_untold_told) {
        forget_untold(pages);
    }
}

void untold_free(pages_state *pages) {
    forget_untold(pages);
    forget_undrawn(pages);
    cJSON_Delete(pages->untold_kept);
    pages->untold_kept = NULL;
}

/** Whether the entries are told by the next page, or there are none; 0 when memory ran out, which leaves them for later. */
static int take_in(pages_state *pages, cJSON *kept, const known *read) {
    sheet_role role = ROLE_WARNING;
    if (kept == NULL || kept->child == NULL) {
        cJSON_Delete(kept);
        return kept != NULL;
    }
    char *text = untold_runs_said(kept, read, &pages->clock, &role);
    spisor_mutex_lock(&pages->mutex);
    int is_added = add_text(pages, text, role);
    if (is_added) {
        pages->untold_kept = kept;
    }
    spisor_mutex_unlock(&pages->mutex);
    spisor_memory_release(text);
    if (!is_added) {
        cJSON_Delete(kept);
    }
    return is_added;
}

void untold_take(pages_state *pages, const known *read) {
    if (!pages->is_untold_taken) {
        pages->is_untold_taken = take_in(pages, untold_file_read(read->state, pages->host_id), read);
    }
}

void untold_let_go(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    cJSON *told = pages->is_kept_told ? pages->untold_kept : NULL;
    char *state = told == NULL ? NULL : state_joined(pages->known.state, NULL);
    if (state != NULL) {
        pages->untold_kept = NULL;
        pages->is_kept_told = 0;
    }
    spisor_mutex_unlock(&pages->mutex);
    if (state != NULL) {
        untold_file_change(state, pages->host_id, NULL, told);
        cJSON_Delete(told);
        spisor_memory_release(state);
    }
}

void untold_keep(pages_state *pages) {
    untold_let_go(pages);
    untold_add_undrawn(pages);
    if (pages->is_untold_told || pages->known.state == NULL) {
        return;
    }
    if (pages->has_unnamed_run) {
        add_run(pages, untold_run_unnamed(pages));
    }
    if (cJSON_GetArraySize(pages->untold_runs) > 0) {
        untold_file_change(pages->known.state, pages->host_id, pages->untold_runs, NULL);
    }
}

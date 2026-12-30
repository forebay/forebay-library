#include "pages/untold.h"

#include <string.h>

#include "pages/declared.h"
#include "pages/untold_file.h"
#include "pages/untold_news.h"
#include "pages/untold_run.h"
#include "spisor/allocation.h"

#define MEMORY_RAN_OUT "memory ran out, so look whether it was done"

static const char *between(const char *before) {
    size_t length = before == NULL ? 0 : strlen(before);
    return length == 0 ? "" : strchr(".!?", before[length - 1]) != NULL ? " " : ". ";
}

static sheet_role graver(sheet_role one, sheet_role other) {
    return one == ROLE_DANGER || other == ROLE_DANGER ? ROLE_DANGER : ROLE_WARNING;
}

/** Adds the news, taken over, NULL as memory running out leaves it. */
static void add(pages_state *pages, untold_news *news) {
    if (news == NULL) {
        pages->has_lost_untold = 1;
        pages->is_lost_told = 0;
        return;
    }
    untold_news_add(&pages->untold, news);
}

/** What the plugin said, `before` it naming the action; NULL when memory runs out. */
static char *said_by(const pages_flow *flow, const char *opening, const char *before, const char *said) {
    char *shown = flow_without_secrets(flow, said);
    char *text = shown == NULL ? NULL : state_joined(opening, flow_called(flow), before, shown, NULL);
    spisor_memory_release(shown);
    return text;
}

/** The news of a run that closing the pages keeps, `text` taken over; NULL when memory runs out. */
static untold_news *news_of(const pages_state *pages, const pages_flow *flow, const job_outcome *outcome, char *text,
                            sheet_role role) {
    untold_news *news = untold_news_new(text, role, flow->plugin);
    if (news != NULL) {
        news->is_to_keep = 1;
        news->run = untold_run_of(pages, flow->plugin, flow->action->string, outcome);
    }
    return news;
}

typedef struct words {
    /** NULL when memory ran out. */
    char *text;
    sheet_role role;
} words;

/** 0 for an answer that leaves nothing to say. */
static int words_of_answer(const pages_flow *flow, const cJSON *answer, const char *opening, words *made) {
    const cJSON *ask = cJSON_GetObjectItemCaseSensitive(answer, "ask");
    const char *said = untold_said_in(answer);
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
            add(pages, news_of(pages, flow, outcome, state_joined("Stopped before it finished.", NULL), ROLE_WARNING));
        }
    } else if (words_of(flow, outcome, "It was done already when it was to be stopped. ", &made)) {
        add(pages, news_of(pages, flow, outcome, made.text, made.role));
    }
}

/** Whether it says something else than its last answer did, which is remembered. */
static int says_something_new(connector *asked, const char *said) {
    int is_new = said != NULL && (asked->said == NULL || strcmp(asked->said, said) != 0);
    if (is_new || said == NULL) {
        spisor_memory_release(asked->said);
        asked->said = said == NULL ? NULL : spisor_memory_duplicate_text(said);
    }
    return is_new;
}

void untold_add_listing(pages_state *pages, connector *asked, const job_outcome *outcome) {
    const char *said = outcome->is_answered ? untold_said_in(outcome->answer) : NULL;
    if (outcome->is_answered && says_something_new(asked, said)) {
        add(pages, untold_news_new(state_joined(declared_name(asked->manifest), ": ", said, NULL), ROLE_WARNING, asked->id));
    }
}

static void forget_undrawn(pages_state *pages) {
    untold_news_free(pages->undrawn);
    pages->undrawn = NULL;
    pages->has_undrawn = 0;
}

void untold_await_drawing(pages_state *pages, const pages_flow *flow, const job_outcome *outcome) {
    words made = {NULL, ROLE_WARNING};
    untold_add_undrawn(pages);
    pages->has_undrawn = words_of(flow, outcome, "", &made);
    pages->undrawn = pages->has_undrawn ? news_of(pages, flow, outcome, made.text, made.role) : NULL;
}

void untold_add_undrawn(pages_state *pages) {
    if (pages->has_undrawn) {
        add(pages, pages->undrawn);
        pages->undrawn = NULL;
        pages->has_undrawn = 0;
    }
}

void untold_note_drawn(pages_state *pages, const sheet *sheet) {
    if (!sheet->failed && sheet->move_count == 0) {
        for (untold_news *news = pages->untold; news != NULL; news = news->next) {
            news->is_told = 1;
        }
        pages->is_lost_told = 1;
        forget_undrawn(pages);
    }
}

static const char *with(sheet *sheet, const char *before, const char *text) {
    return before == NULL ? text : sheet_joined(sheet, before, between(before), text, NULL);
}

int untold_tell(pages_state *pages, sheet *sheet, const char *notice, sheet_role role) {
    const char *whole = notice;
    sheet_role gravest = notice == NULL ? ROLE_WARNING : role;
    if (pages->untold == NULL && !pages->has_lost_untold) {
        return 0;
    }
    for (const untold_news *news = pages->untold; news != NULL; news = news->next) {
        whole = with(sheet, whole, news->text);
        gravest = graver(gravest, news->role);
    }
    if (pages->has_lost_untold) {
        whole = with(sheet, whole, UNTOLD_UNNAMED);
        gravest = ROLE_DANGER;
    }
    sheet_status(sheet, whole, gravest);
    return 1;
}

void untold_drop_told(pages_state *pages) {
    untold_news_drop_told(&pages->untold);
    pages->has_lost_untold = pages->has_lost_untold && !pages->is_lost_told;
}

void untold_free(pages_state *pages) {
    while (pages->untold != NULL) {
        untold_news *news = pages->untold;
        pages->untold = news->next;
        untold_news_free(news);
    }
    forget_undrawn(pages);
}

/** Whether the entries are told by the next page, or there are none; 0 when memory ran out, which leaves them for later. */
static int take_in(pages_state *pages, cJSON *kept, const known *read) {
    sheet_role role = ROLE_WARNING;
    if (kept == NULL || kept->child == NULL) {
        cJSON_Delete(kept);
        return kept != NULL;
    }
    untold_news *news = untold_news_new(untold_runs_said(kept, read, &pages->clock, &role), ROLE_WARNING, NULL);
    if (news == NULL) {
        cJSON_Delete(kept);
        return 0;
    }
    news->role = role;
    news->kept = kept;
    spisor_mutex_lock(&pages->mutex);
    untold_news_add(&pages->untold, news);
    spisor_mutex_unlock(&pages->mutex);
    return 1;
}

void untold_take(pages_state *pages, const known *read) {
    if (!pages->is_untold_taken) {
        pages->is_untold_taken = take_in(pages, untold_file_read(read->state, pages->host_id), read);
    }
}

/** The entries of the file that a page has said, taken from their news; NULL for none. */
static cJSON *told_entries(pages_state *pages) {
    for (untold_news *news = pages->untold; news != NULL; news = news->next) {
        if (news->is_told && news->kept != NULL) {
            cJSON *kept = news->kept;
            news->kept = NULL;
            return kept;
        }
    }
    return NULL;
}

void untold_let_go(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    cJSON *told = told_entries(pages);
    char *state = told == NULL ? NULL : state_joined(pages->known.state, NULL);
    spisor_mutex_unlock(&pages->mutex);
    if (state != NULL) {
        untold_file_change(state, pages->host_id, NULL, told);
    }
    cJSON_Delete(told);
    spisor_memory_release(state);
}

/** The entries of all that no page has said, one without a name standing for those memory did not reach to name. */
static cJSON *entries_to_keep(pages_state *pages) {
    cJSON *entries = cJSON_CreateArray();
    int is_one_lost = pages->has_lost_untold && !pages->is_lost_told;
    for (untold_news *news = pages->untold; news != NULL; news = news->next) {
        if (news->is_to_keep && !news->is_told) {
            int is_added = news->run != NULL && cJSON_AddItemToArray(entries, news->run);
            news->run = is_added ? NULL : news->run;
            is_one_lost = is_one_lost || !is_added;
        }
    }
    cJSON *unnamed = is_one_lost ? untold_run_unnamed(pages) : NULL;
    if (!cJSON_AddItemToArray(entries, unnamed)) {
        cJSON_Delete(unnamed);
    }
    return entries;
}

void untold_keep(pages_state *pages) {
    untold_let_go(pages);
    untold_add_undrawn(pages);
    cJSON *entries = pages->known.state == NULL ? NULL : entries_to_keep(pages);
    if (cJSON_GetArraySize(entries) > 0) {
        untold_file_change(pages->known.state, pages->host_id, entries, NULL);
    }
    cJSON_Delete(entries);
}

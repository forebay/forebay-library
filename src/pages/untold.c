#include "pages/untold.h"

#include <string.h>

#include "pages/declared.h"
#include "spisor/allocation.h"
#include "store_document.h"

#define UNNAMED "Memory ran out over what an action came to. Look at what its plugin shows before you run it again."
#define MEMORY_RAN_OUT "memory ran out, so look whether it was done"

static const store_document_kind UNTOLD = {1, "untold"};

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

/** Adds the text, freed, NULL as memory running out leaves it. */
static void add(pages_state *pages, char *text, sheet_role role) {
    untold_drop_told(pages);
    char *whole = text == NULL ? NULL : behind(pages->untold, text);
    spisor_memory_release(text);
    if (whole == NULL) {
        pages->has_unnamed_untold = 1;
        return;
    }
    pages->untold_role = pages->untold == NULL ? role : graver(pages->untold_role, role);
    spisor_memory_release(pages->untold);
    pages->untold = whole;
}

/** What the plugin said, `before` it naming the action; NULL when memory runs out. */
static char *said_by(const pages_flow *flow, const char *opening, const char *before, const char *said) {
    char *shown = flow_without_secrets(flow, said);
    char *text = shown == NULL ? NULL : state_joined(opening, flow_called(flow), before, shown, NULL);
    spisor_memory_release(shown);
    return text;
}

typedef struct words {
    /** NULL when memory ran out. */
    char *text;
    sheet_role role;
} words;

/** 0 for an answer that leaves nothing to say. */
static int words_of_answer(const pages_flow *flow, const cJSON *answer, const char *opening, words *made) {
    const cJSON *ask = cJSON_GetObjectItemCaseSensitive(answer, "ask");
    const char *said = ask == NULL ? flow_said(answer) : declared_text(ask, "say");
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
            add(pages, state_joined("Stopped before it finished.", NULL), ROLE_WARNING);
        }
    } else if (words_of(flow, outcome, "It was done already when it was to be stopped. ", &made)) {
        add(pages, made.text, made.role);
    }
}

static void forget_undrawn(pages_state *pages) {
    spisor_memory_release(pages->undrawn);
    pages->undrawn = NULL;
    pages->has_undrawn = 0;
}

void untold_await_drawing(pages_state *pages, const pages_flow *flow, const job_outcome *outcome) {
    words made = {NULL, ROLE_WARNING};
    untold_add_undrawn(pages);
    pages->has_undrawn = words_of(flow, outcome, "", &made);
    pages->undrawn = made.text;
    pages->undrawn_role = made.role;
}

void untold_add_undrawn(pages_state *pages) {
    if (pages->has_undrawn) {
        char *text = pages->undrawn;
        pages->undrawn = NULL;
        pages->has_undrawn = 0;
        add(pages, text, pages->undrawn_role);
    }
}

void untold_note_drawn(pages_state *pages, const sheet *sheet) {
    if (!sheet->failed && sheet->move_count == 0) {
        pages->is_untold_told = pages->untold != NULL || pages->has_unnamed_untold;
        forget_undrawn(pages);
    }
}

int untold_tell(pages_state *pages, sheet *sheet, const char *notice, sheet_role role) {
    const char *parts[] = {notice, pages->untold, pages->has_unnamed_untold ? UNNAMED : NULL};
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
}

void untold_drop_told(pages_state *pages) {
    if (pages->is_untold_told) {
        forget_untold(pages);
    }
}

void untold_free(pages_state *pages) {
    forget_untold(pages);
    forget_undrawn(pages);
}

static char *path_under(const pages_state *pages, const char *state) {
    return state_joined(state, "/forebay/untold/", pages->host_id, ".json", NULL);
}

static sheet_role role_in(const cJSON *entry) {
    return declared_is_set(entry, "isDanger") ? ROLE_DANGER : ROLE_WARNING;
}

/** The document's entry saying the text, a NULL one empty; 0 when memory runs out. */
static int put_entry(cJSON *document, const char *text, sheet_role role) {
    cJSON *entry = cJSON_CreateObject();
    int is_put = entry != NULL &&
                 (text == NULL || (cJSON_AddStringToObject(entry, "text", text) != NULL &&
                                   cJSON_AddBoolToObject(entry, "isDanger", role == ROLE_DANGER) != NULL)) &&
                 cJSON_ReplaceItemInObjectCaseSensitive(document, UNTOLD.member, entry);
    if (!is_put) {
        cJSON_Delete(entry);
    }
    return is_put;
}

static int is_anything_kept(const char *path) {
    cJSON *document = NULL;
    int is_damaged = 0;
    store_document_read(path, &UNTOLD, &document, &is_damaged);
    int is_kept = declared_text(cJSON_GetObjectItemCaseSensitive(document, UNTOLD.member), "text") != NULL;
    cJSON_Delete(document);
    return is_kept;
}

/** Moves what the file keeps to *text, freed; 0 when memory ran out or another program has the file, which keeps it then. */
static int take_file(const char *path, char **text, sheet_role *role) {
    cJSON *document = NULL;
    spisor_lock *guard = NULL;
    store_document_status status = store_document_open(path, &UNTOLD, &guard, &document);
    const cJSON *entry = cJSON_GetObjectItemCaseSensitive(document, UNTOLD.member);
    const char *kept = declared_text(entry, "text");
    int is_taken = status == STORE_DOCUMENT_READY;
    if (is_taken && kept != NULL) {
        *text = spisor_memory_duplicate_text(kept);
        *role = role_in(entry);
        is_taken = *text != NULL && put_entry(document, NULL, *role) &&
                   store_document_write(path, document) != STORE_DOCUMENT_OUT_OF_MEMORY;
    }
    if (!is_taken) {
        spisor_memory_release(*text);
        *text = NULL;
    }
    cJSON_Delete(document);
    spisor_unlock(guard);
    return is_taken;
}

void untold_take(pages_state *pages, const char *state) {
    char *path = pages->is_untold_taken ? NULL : path_under(pages, state);
    char *text = NULL;
    sheet_role role = ROLE_WARNING;
    if (path == NULL) {
        return;
    }
    pages->is_untold_taken = !is_anything_kept(path) || take_file(path, &text, &role);
    spisor_memory_release(path);
    if (text != NULL) {
        spisor_mutex_lock(&pages->mutex);
        add(pages, text, role);
        spisor_mutex_unlock(&pages->mutex);
    }
}

static void keep_in(const char *path, const char *text, sheet_role role) {
    cJSON *document = NULL;
    spisor_lock *guard = NULL;
    if (store_document_open(path, &UNTOLD, &guard, &document) == STORE_DOCUMENT_READY) {
        const cJSON *entry = cJSON_GetObjectItemCaseSensitive(document, UNTOLD.member);
        const char *before = declared_text(entry, "text");
        char *whole = behind(before, text);
        if (whole != NULL && put_entry(document, whole, before == NULL ? role : graver(role_in(entry), role))) {
            store_document_write(path, document);
        }
        spisor_memory_release(whole);
    }
    cJSON_Delete(document);
    spisor_unlock(guard);
}

void untold_keep(pages_state *pages) {
    untold_add_undrawn(pages);
    int is_named = pages->untold != NULL;
    if (pages->is_untold_told || pages->known.state == NULL || (!is_named && !pages->has_unnamed_untold)) {
        return;
    }
    char *path = path_under(pages, pages->known.state);
    if (path != NULL) {
        keep_in(path, is_named ? pages->untold : UNNAMED, is_named ? pages->untold_role : ROLE_DANGER);
    }
    spisor_memory_release(path);
}

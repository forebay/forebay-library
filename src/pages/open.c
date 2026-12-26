#include "pages/open.h"

#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "pages/flow.h"
#include "pages/jobs.h"
#include "pages/offering.h"
#include "pages/page.h"
#include "pages/teller.h"
#include "pages/untold.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"

#define ASK_AGAIN_KEY "r"
#define OFFERS_SHAPE SPISOR_SHAPE_THROUGH(forebay_pages_offers_answer, storage)

struct forebay_pages_handle {
    pages_state state;
    const terminal_writer *writer;
    const forebay_pages_chooser *chooser;
    char *prefix;
    terminal_program program;
};

static const page_kind *const PAGE_KINDS[] = {&PROVIDERS_PAGE, &PROVIDER_PAGE,      &ADD_PAGE,
                                              &ACCOUNTS_PAGE,  &ITEM_ACCOUNTS_PAGE, &ACCOUNT_PAGE,
                                              &PICK_MODEL_PAGE, &ACTION_PAGE};

typedef struct page_found {
    const page_kind *kind;
    const char *rest;
} page_found;

static int is_kind(const page_kind *kind, const char *name, const char **rest) {
    *rest = page_after(name, kind->name);
    return *rest != NULL && (kind->name[strlen(kind->name) - 1] == '/' || (*rest)[0] == '\0');
}

/** The kind of the page, NULL for a name that is none of these pages'. */
static page_found find(const forebay_pages_handle *pages, const char *page) {
    page_found found = {NULL, NULL};
    const char *name = page == NULL ? NULL : page_after(page, pages->prefix);
    for (size_t index = 0; name != NULL && index < sizeof PAGE_KINDS / sizeof *PAGE_KINDS; index++) {
        const char *rest = NULL;
        if (is_kind(PAGE_KINDS[index], name, &rest)) {
            found = (page_found){PAGE_KINDS[index], rest};
        }
    }
    return found;
}

/** Opens a page of the program's; 0 when it does not come to that. */
static int go(const forebay_pages_handle *pages, const char *prefix, const char *page) {
    char *name = state_joined(prefix, page, NULL);
    int is_opened = name != NULL && pages->writer->go(pages->writer->context, name) == SPISOR_OK;
    spisor_memory_release(name);
    return is_opened;
}

static int go_to_plugins(forebay_pages_handle *pages, const char *page) {
    int is_opened = pages->state.plugin_pages != NULL && go(pages, pages->state.plugin_pages, page);
    spisor_mutex_lock(&pages->state.mutex);
    pages->state.went_to_plugins |= is_opened;
    spisor_mutex_unlock(&pages->state.mutex);
    return is_opened;
}

static void choose(forebay_pages_handle *pages, const sheet_move *move) {
    const forebay_pages_chooser *chooser = pages->chooser;
    if (chooser != NULL && chooser->chosen(chooser->context, &move->choice) == SPISOR_OK) {
        pages->writer->back(pages->writer->context);
        return;
    }
    spisor_mutex_lock(&pages->state.mutex);
    pages->state.is_answered = 0;
    state_notice(&pages->state, state_joined("That choice was not taken. Choose again, or leave.", NULL), ROLE_DANGER);
    spisor_mutex_unlock(&pages->state.mutex);
}

/** Makes the sheet's moves; 0 when a page it goes to could not be opened. */
static int make_moves(forebay_pages_handle *pages, const sheet *sheet) {
    int is_made = !sheet->failed;
    for (size_t index = 0; is_made && index < sheet->move_count; index++) {
        const sheet_move *move = &sheet->moves[index];
        if (move->kind == MOVE_BACK) {
            pages->writer->back(pages->writer->context);
        } else if (move->kind == MOVE_GO) {
            is_made = go(pages, pages->prefix, move->page);
        } else if (move->kind == MOVE_PLUGIN) {
            is_made = go_to_plugins(pages, move->page);
        } else if (move->kind == MOVE_CHOOSE) {
            choose(pages, move);
        }
    }
    return is_made;
}

/** An action whose page did not open is dropped before it began, or no other could be begun after it. */
static void give_up_move(pages_state *state) {
    pages_flow *dropped = NULL;
    spisor_mutex_lock(&state->mutex);
    state->is_short = 1;
    if (state->flow != NULL && state->flow->phase == FLOW_NEW) {
        dropped = state->flow;
        state->flow = NULL;
    }
    spisor_mutex_unlock(&state->mutex);
    flow_free(dropped);
}

static void read_when_due(pages_state *state) {
    if ((!state->is_read || state->went_to_plugins) && !state->is_reading) {
        state->went_to_plugins = 0;
        jobs_read(state);
    }
}

#define SHORT_NOTICE "Memory ran out, so that was not done. Close something else, then try again."

static void tell_notice(pages_state *state, sheet *sheet) {
    const char *notice = state->is_short ? SHORT_NOTICE : state->notice;
    sheet_role role = state->is_short ? ROLE_DANGER : state->notice_role;
    if (!untold_tell(state, sheet, notice, role) && notice != NULL) {
        sheet_status(sheet, notice, role);
    }
    untold_note_drawn(state, sheet);
}

static spisor_status tell(void *context, const char *page) {
    forebay_pages_handle *pages = context;
    const page_found found = find(pages, page);
    sheet sheet = {0};
    if (found.kind == NULL) {
        return SPISOR_MALFORMED;
    }
    jobs_collect(&pages->state);
    untold_let_go(&pages->state);
    spisor_mutex_lock(&pages->state.mutex);
    read_when_due(&pages->state);
    found.kind->tell(&pages->state, &sheet, found.rest);
    if (found.kind != &ACTION_PAGE) {
        sheet_key(&sheet, ASK_AGAIN_KEY, "ask again");
    }
    tell_notice(&pages->state, &sheet);
    spisor_mutex_unlock(&pages->state.mutex);
    teller_tell(pages->writer, &sheet);
    make_moves(pages, &sheet);
    sheet_free(&sheet);
    return SPISOR_OK;
}

static spisor_status chosen(void *context, const char *page, const char *row, const char *key) {
    forebay_pages_handle *pages = context;
    const page_found found = find(pages, page);
    sheet sheet = {0};
    if (found.kind == NULL || row == NULL || key == NULL) {
        return SPISOR_MALFORMED;
    }
    const int asks_again = strcmp(key, ASK_AGAIN_KEY) == 0 && found.kind != &ACTION_PAGE;
    untold_let_go(&pages->state);
    spisor_mutex_lock(&pages->state.mutex);
    if (pages->state.notice != NULL) {
        untold_add_undrawn(&pages->state);
    }
    state_clear_notice(&pages->state);
    untold_drop_told(&pages->state);
    if (asks_again) {
        jobs_read(&pages->state);
    } else if (strcmp(key, "enter") == 0) {
        found.kind->chosen(&pages->state, &sheet, found.rest, row);
    }
    spisor_mutex_unlock(&pages->state.mutex);
    if (asks_again) {
        jobs_stop_late(&pages->state);
    }
    if (!make_moves(pages, &sheet)) {
        give_up_move(&pages->state);
    }
    sheet_free(&sheet);
    return SPISOR_OK;
}

static spisor_status filled(void *context, const char *page, const char *field, const char *value) {
    forebay_pages_handle *pages = context;
    const page_found found = find(pages, page);
    if (found.kind == NULL || field == NULL || value == NULL) {
        return SPISOR_MALFORMED;
    }
    if (found.kind->filled != NULL) {
        spisor_mutex_lock(&pages->state.mutex);
        found.kind->filled(&pages->state, field, value);
        spisor_mutex_unlock(&pages->state.mutex);
    }
    return SPISOR_OK;
}

static spisor_status left(void *context, const char *page) {
    forebay_pages_handle *pages = context;
    const page_found found = find(pages, page);
    if (found.kind == NULL) {
        return SPISOR_MALFORMED;
    }
    if (found.kind->left != NULL) {
        found.kind->left(&pages->state);
    }
    return SPISOR_OK;
}

static spisor_status draw(void *context, const char *page, const char *area, uint32_t columns, uint32_t lines) {
    (void)context;
    (void)page;
    (void)area;
    (void)columns;
    (void)lines;
    return SPISOR_OK;
}

static void changed(void *context) {
    const terminal_writer *writer = context;
    writer->changed(writer->context);
}

static void free_pages(forebay_pages_handle *pages) {
    pages_state *state = &pages->state;
    for (size_t index = 0; state->environment != NULL && index < state->environment_count; index++) {
        spisor_memory_release((char *)state->environment[index].name);
        spisor_memory_release((char *)state->environment[index].value);
    }
    known_free(&state->known);
    flow_free(state->flow);
    state_clear_notice(state);
    untold_free(state);
    spisor_memory_release(state->environment);
    spisor_memory_release(state->read_failure);
    spisor_memory_release(state->question);
    spisor_memory_release(state->plugin_pages);
    spisor_memory_release(state->host_id);
    spisor_memory_release(pages->prefix);
    spisor_memory_release(pages);
}

/** @implNote An empty environment stays one, not NULL, which stands for this process's own. */
static int copy_environment(pages_state *state, const forebay_pages_open_argument *argument) {
    if (argument->environment == NULL) {
        return 1;
    }
    state->environment = spisor_memory_allocate_zeroed(argument->environment_count + 1, sizeof *state->environment);
    state->environment_count = state->environment == NULL ? 0 : argument->environment_count;
    for (size_t index = 0; index < state->environment_count; index++) {
        state->environment[index].name = spisor_memory_duplicate_text(argument->environment[index].name);
        state->environment[index].value = spisor_memory_duplicate_text(argument->environment[index].value);
        if (state->environment[index].name == NULL || state->environment[index].value == NULL) {
            return 0;
        }
    }
    return state->environment != NULL;
}

static int fill(forebay_pages_handle *pages, const forebay_pages_open_argument *argument) {
    pages_state *state = &pages->state;
    const spisor_mutex unheld = SPISOR_MUTEX_INIT;
    state->mutex = unheld;
    state->ui = argument->ui;
    state->processes = argument->processes;
    state->places = argument->places;
    state->changed = changed;
    state->changed_context = (void *)argument->writer;
    pages->writer = argument->writer;
    pages->chooser = argument->chooser;
    state->offers_changed = argument->chooser == NULL ? NULL : argument->chooser->changed;
    state->offers_context = argument->chooser == NULL ? NULL : argument->chooser->context;
    pages->program = (terminal_program){(uint32_t)sizeof(terminal_program), pages, tell, chosen, filled, left, draw};
    pages->prefix = spisor_memory_duplicate_text(argument->prefix);
    state->host_id = spisor_memory_duplicate_text(argument->host_id);
    state->plugin_pages = argument->plugin_pages == NULL ? NULL : spisor_memory_duplicate_text(argument->plugin_pages);
    return pages->prefix != NULL && state->host_id != NULL &&
           (argument->plugin_pages == NULL || state->plugin_pages != NULL) && copy_environment(state, argument);
}

#define REACHES(definition, type, last) \
    ((definition) != NULL && spisor_has_shape((definition)->size, SPISOR_SHAPE_THROUGH(type, last)))

static spisor_status check_environment(const forebay_pages_open_argument *argument, spisor_refusal *refusal) {
    if (argument->environment == NULL && argument->environment_count != 0) {
        return forebay_refuse_member(refusal, "environment", "is missing beside a count");
    }
    for (size_t index = 0; index < argument->environment_count; index++) {
        if (argument->environment[index].name == NULL || argument->environment[index].value == NULL) {
            return forebay_refuse_member(refusal, "environment", "holds a variable without a name or a value");
        }
    }
    return SPISOR_OK;
}

static spisor_status check(const forebay_pages_open_argument *argument, spisor_refusal *refusal) {
    if (!REACHES(argument->writer, terminal_writer, stand)) {
        return forebay_refuse_member(refusal, "writer", "is missing or short of its first shape");
    }
    if (argument->prefix == NULL) {
        return forebay_refuse_member(refusal, "prefix", "is missing; an empty text is none");
    }
    if (!forebay_is_text(argument->host_id)) {
        return forebay_refuse_member(refusal, "host_id", "is missing or empty");
    }
    if (argument->chooser != NULL && !REACHES(argument->chooser, forebay_pages_chooser, changed)) {
        return forebay_refuse_member(refusal, "chooser", "is short of its first shape");
    }
    if (!REACHES(argument->ui, runtime_ui_definition, release_session_answer)) {
        return forebay_refuse_member(refusal, "ui", "is missing or answers no session");
    }
    if (!REACHES(argument->processes, runtime_processes_definition, release_reach_answer)) {
        return forebay_refuse_member(refusal, "processes", "is missing or runs no action");
    }
    if (!REACHES(argument->places, runtime_places_definition, release_refusal)) {
        return forebay_refuse_member(refusal, "places", "is missing or short of its first shape");
    }
    return check_environment(argument, refusal);
}

spisor_status pages_open_with(const pages_clock *clock, const pages_threads *threads,
                              const forebay_pages_open_argument *argument, forebay_pages_handle **pages,
                              const terminal_program **program, spisor_refusal *refusal) {
    if (argument == NULL || pages == NULL || program == NULL ||
        !spisor_has_shape(argument->size, SPISOR_SHAPE_THROUGH(forebay_pages_open_argument, places))) {
        return spisor_refuse_shape(refusal, "pages' open");
    }
    *pages = NULL;
    *program = NULL;
    spisor_status status = check(argument, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    forebay_pages_handle *made = spisor_memory_allocate_zeroed(1, sizeof *made);
    if (made == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    made->state.clock = *clock;
    made->state.threads = *threads;
    if (!fill(made, argument)) {
        free_pages(made);
        return SPISOR_OUT_OF_MEMORY;
    }
    *pages = made;
    *program = &made->program;
    return SPISOR_OK;
}

static spisor_status open_pages(void *context, const forebay_pages_open_argument *argument, forebay_pages_handle **pages,
                                const terminal_program **program, spisor_refusal *refusal) {
    (void)context;
    return pages_open_with(&PAGES_SYSTEM_CLOCK, &PAGES_SYSTEM_THREADS, argument, pages, program, refusal);
}

static void close_pages(void *context, forebay_pages_handle *pages) {
    (void)context;
    if (pages != NULL) {
        jobs_end(&pages->state);
        untold_keep(&pages->state);
        free_pages(pages);
    }
}

static void release_offers(void *context, forebay_pages_offers_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, OFFERS_SHAPE)) {
        forebay_storage_release(answer->storage);
        SPISOR_CLEAR_ANSWER(answer, OFFERS_SHAPE);
    }
}

static spisor_status answer_offers(void *context, forebay_pages_handle *pages, forebay_pages_offers_answer *answer,
                                   spisor_refusal *refusal) {
    if (!SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, OFFERS_SHAPE, answer->provider_count)) {
        return spisor_refuse_shape(refusal, "pages' offers");
    }
    if (pages == NULL) {
        return forebay_refuse_member(refusal, "pages", "pages that open answered");
    }
    spisor_mutex_lock(&pages->state.mutex);
    read_when_due(&pages->state);
    int is_filled = offering_fill(&pages->state, answer);
    spisor_mutex_unlock(&pages->state.mutex);
    if (!is_filled) {
        release_offers(context, answer);
        return SPISOR_OUT_OF_MEMORY;
    }
    return SPISOR_OK;
}

static const forebay_pages_definition DEFINITION = {
    (uint32_t)sizeof(forebay_pages_definition), NULL, open_pages, close_pages, spisor_release_refusal, answer_offers,
    release_offers};

const void *forebay_pages_definition_of(void) {
    return &DEFINITION;
}

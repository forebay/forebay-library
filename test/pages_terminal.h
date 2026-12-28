#ifndef FOREBAY_TEST_PAGES_TERMINAL_H
#define FOREBAY_TEST_PAGES_TERMINAL_H

/**
 * @file
 * A terminal that keeps what a page tells as lines of text, and follows `go`, `back`, `stand`, the search and the cursor
 * as terminal.pages.0's CONTRACT.md says. Everything it was ever told is kept in `everything`, so a test can look for what
 * must not be anywhere.
 */

#include <stdio.h>
#include <string.h>

#include "terminal/pages.h"

#define STAND_IN_TEXT_BYTES 200000
#define STAND_IN_PAGES 8
#define STAND_IN_ROWS 600

typedef struct seen_row {
    char id[160];
    char text[400];
} seen_row;

typedef struct stand_in_terminal {
    terminal_writer writer;
    const terminal_program *program;
    char pages[STAND_IN_PAGES][160];
    int depth;
    char going[160];
    int is_going;
    int is_leaving;
    char stand[160];
    /** The id of the row the cursor is on. */
    char cursor[160];
    seen_row rows[STAND_IN_ROWS];
    int row_count;
    char page[STAND_IN_TEXT_BYTES];
    char everything[STAND_IN_TEXT_BYTES * 4];
    volatile long changes;
} stand_in_terminal;

static inline void keep(char *text, size_t size, const char *added) {
    size_t length = strlen(text);
    snprintf(text + length, size - length, "%s", added);
}

static inline void say(void *context, const char *line) {
    stand_in_terminal *terminal = context;
    keep(terminal->page, sizeof terminal->page, line);
    keep(terminal->everything, sizeof terminal->everything, line);
}

static inline const char *or_none(const char *text) {
    return text == NULL ? "" : text;
}

static inline spisor_status stand_in_changed(void *context) {
    ((stand_in_terminal *)context)->changes++;
    return SPISOR_OK;
}

static inline spisor_status stand_in_go(void *context, const char *page) {
    stand_in_terminal *terminal = context;
    snprintf(terminal->going, sizeof terminal->going, "%s", page);
    terminal->is_going = 1;
    return SPISOR_OK;
}

static inline spisor_status stand_in_back(void *context) {
    ((stand_in_terminal *)context)->is_leaving = 1;
    return SPISOR_OK;
}

static inline spisor_status stand_in_hand_over(void *context) {
    (void)context;
    return SPISOR_REFUSED;
}

static inline spisor_status stand_in_await_key(void *context, const char *words) {
    (void)context;
    (void)words;
    return SPISOR_REFUSED;
}

static inline spisor_status say_text(void *context, const char *kind, const char *text) {
    char line[2000];
    snprintf(line, sizeof line, "%s%s\n", kind, or_none(text));
    say(context, line);
    return SPISOR_OK;
}

static inline spisor_status stand_in_title(void *context, const char *title, const char *beside) {
    (void)beside;
    return say_text(context, "# ", title);
}

static inline spisor_status stand_in_text(void *context, const char *text, uint32_t role) {
    (void)role;
    return say_text(context, "", text);
}

static inline spisor_status stand_in_heading(void *context, const char *heading) {
    return say_text(context, "-- ", heading);
}

static inline spisor_status stand_in_column(void *context, const terminal_column *column) {
    char line[200];
    snprintf(line, sizeof line, "%s, goes %u", column->label, column->rank);
    return say_text(context, "| ", line);
}

static inline spisor_status stand_in_row(void *context, const terminal_row *row) {
    stand_in_terminal *terminal = context;
    seen_row *seen = &terminal->rows[terminal->row_count < STAND_IN_ROWS - 1 ? terminal->row_count++ : STAND_IN_ROWS - 1];
    snprintf(seen->id, sizeof seen->id, "%s", or_none(row->id));
    snprintf(seen->text, sizeof seen->text, "%s", row->label);
    for (size_t index = 0; index < row->cell_count; index++) {
        keep(seen->text, sizeof seen->text, " : ");
        keep(seen->text, sizeof seen->text, row->cells[index].text);
    }
    say_text(context, "> ", seen->text);
    if (row->about != NULL) {
        say_text(context, "    about ", row->about);
    }
    return SPISOR_OK;
}

static inline spisor_status stand_in_bar(void *context, const terminal_bar *bar) {
    return say_text(context, "bar ", bar->label);
}

static inline spisor_status stand_in_field(void *context, const terminal_field *field) {
    char line[1000];
    int written = snprintf(line, sizeof line, "%s [%s%s]", field->label, or_none(field->value), field->is_held ? "held" : "");
    for (size_t index = 0; index < field->choice_count && written > 0 && (size_t)written < sizeof line; index++) {
        written += snprintf(line + written, sizeof line - (size_t)written, " /%s", field->choices[index].label);
    }
    say_text(context, field->kind == TERMINAL_KIND_SECRET ? "secret " : "field ", line);
    if (field->help != NULL) {
        say_text(context, "    help ", field->help);
    }
    if (field->problem != NULL) {
        say_text(context, "    problem ", field->problem);
    }
    return SPISOR_OK;
}

static inline spisor_status stand_in_area(void *context, const terminal_area *area) {
    return say_text(context, "area ", area->id);
}

static inline spisor_status stand_in_put(void *context, const terminal_put *put) {
    return say_text(context, "put ", put->text);
}

static inline spisor_status stand_in_tab(void *context, const char *id, const char *label, uint32_t is_shown) {
    (void)id;
    (void)is_shown;
    return say_text(context, "tab ", label);
}

static inline spisor_status stand_in_search(void *context, const char *label) {
    return say_text(context, "search ", label);
}

static inline spisor_status stand_in_status(void *context, const char *status, uint32_t role) {
    (void)role;
    return say_text(context, "status ", status);
}

static inline spisor_status stand_in_key(void *context, const char *key, const char *label) {
    (void)key;
    return say_text(context, "key ", label);
}

static inline spisor_status stand_in_stand(void *context, const char *id) {
    stand_in_terminal *terminal = context;
    snprintf(terminal->stand, sizeof terminal->stand, "%s", id);
    return SPISOR_OK;
}

static inline void terminal_begin(stand_in_terminal *terminal) {
    memset(terminal, 0, sizeof *terminal);
    terminal->writer = (terminal_writer){(uint32_t)sizeof(terminal_writer), terminal, stand_in_changed, stand_in_go,
                                         stand_in_back, stand_in_hand_over, stand_in_await_key, stand_in_title,
                                         stand_in_text, stand_in_heading,
                                         stand_in_column, stand_in_row, stand_in_bar, stand_in_field, stand_in_area,
                                         stand_in_put, stand_in_tab, stand_in_search, stand_in_status, stand_in_key,
                                         stand_in_stand};
}

static inline int terminal_has_row(const stand_in_terminal *terminal, const char *id) {
    for (int index = 0; index < terminal->row_count; index++) {
        if (id[0] != '\0' && strcmp(terminal->rows[index].id, id) == 0) {
            return 1;
        }
    }
    return 0;
}

static inline void place_cursor(stand_in_terminal *terminal) {
    if (terminal->stand[0] != '\0' && terminal_has_row(terminal, terminal->stand)) {
        snprintf(terminal->cursor, sizeof terminal->cursor, "%s", terminal->stand);
    }
    for (int index = 0; index < terminal->row_count && !terminal_has_row(terminal, terminal->cursor); index++) {
        snprintf(terminal->cursor, sizeof terminal->cursor, "%s", terminal->rows[index].id);
    }
}

static inline const char *terminal_top(const stand_in_terminal *terminal) {
    return terminal->depth == 0 ? "" : terminal->pages[terminal->depth - 1];
}

static inline void terminal_tell(stand_in_terminal *terminal);

static inline void leave_top(stand_in_terminal *terminal) {
    char page[160];
    snprintf(page, sizeof page, "%s", terminal_top(terminal));
    terminal->depth--;
    terminal->cursor[0] = '\0';
    terminal->program->left(terminal->program->context, page);
}

/** Follows what the program asked for, then tells the page that is seen. */
static inline void terminal_follow(stand_in_terminal *terminal) {
    if (terminal->is_leaving && terminal->depth > 0) {
        terminal->is_leaving = 0;
        leave_top(terminal);
    }
    if (terminal->is_going && terminal->depth < STAND_IN_PAGES) {
        terminal->is_going = 0;
        terminal->cursor[0] = '\0';
        snprintf(terminal->pages[terminal->depth++], sizeof terminal->pages[0], "%s", terminal->going);
    }
    terminal_tell(terminal);
}

static inline void terminal_tell(stand_in_terminal *terminal) {
    terminal->page[0] = '\0';
    terminal->stand[0] = '\0';
    terminal->row_count = 0;
    if (terminal->depth == 0) {
        return;
    }
    if (terminal->program->tell(terminal->program->context, terminal_top(terminal)) != SPISOR_OK) {
        say(terminal, "REFUSED\n");
        return;
    }
    place_cursor(terminal);
    if (terminal->is_leaving || terminal->is_going) {
        terminal_follow(terminal);
    }
}

static inline void terminal_open(stand_in_terminal *terminal, const char *page) {
    stand_in_go(terminal, page);
    terminal_follow(terminal);
}

static inline void terminal_press(stand_in_terminal *terminal, const char *row, const char *key) {
    char page[160];
    snprintf(page, sizeof page, "%s", terminal_top(terminal));
    snprintf(terminal->cursor, sizeof terminal->cursor, "%s", row);
    terminal->program->chosen(terminal->program->context, page, row, key);
    terminal_follow(terminal);
}

static inline void terminal_enter(stand_in_terminal *terminal, const char *row) {
    terminal_press(terminal, row, "enter");
}

static inline void terminal_fill(stand_in_terminal *terminal, const char *field, const char *value) {
    char page[160];
    snprintf(page, sizeof page, "%s", terminal_top(terminal));
    terminal->program->filled(terminal->program->context, page, field, value);
}

static inline void terminal_escape(stand_in_terminal *terminal) {
    terminal->is_leaving = 1;
    terminal_follow(terminal);
}

/** How many rows the library's search leaves for `typed`, which it looks for in the label and the cells. */
static inline int terminal_found(const stand_in_terminal *terminal, const char *typed) {
    int count = 0;
    for (int index = 0; index < terminal->row_count; index++) {
        count += strstr(terminal->rows[index].text, typed) != NULL;
    }
    return count;
}

static inline int terminal_shows(const stand_in_terminal *terminal, const char *text) {
    return strstr(terminal->page, text) != NULL;
}

#endif

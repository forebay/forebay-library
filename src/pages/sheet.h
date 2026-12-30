#ifndef FOREBAY_PAGES_SHEET_H
#define FOREBAY_PAGES_SHEET_H

#include <stddef.h>

#include "forebay/pages.h"

#include "cJSON.h"
#include "pages/id_set.h"
#include "terminal/pages.h"

/**
 * @file
 * What a page says and where it leads, written down whole before any of it is told to the terminal, so no lock is held
 * while the terminal is called. Every text of a sheet lives in it until sheet_free. Memory that runs out marks the sheet
 * `failed` and is never told as a shorter page.
 */

typedef enum sheet_role {
    ROLE_TEXT = TERMINAL_ROLE_TEXT,
    ROLE_MUTED = TERMINAL_ROLE_TEXT_MUTED,
    ROLE_ACCENT = TERMINAL_ROLE_ACCENT_TEXT,
    ROLE_SUCCESS = TERMINAL_ROLE_SUCCESS_TEXT,
    ROLE_WARNING = TERMINAL_ROLE_WARNING_TEXT,
    ROLE_DANGER = TERMINAL_ROLE_DANGER_TEXT
} sheet_role;

typedef enum sheet_part_kind {
    PART_TITLE,
    PART_TEXT,
    PART_HEADING,
    PART_COLUMN,
    PART_ROW,
    PART_FIELD,
    PART_SEARCH,
    PART_STATUS,
    PART_KEY,
    PART_STAND
} sheet_part_kind;

typedef enum sheet_field_kind {
    FIELD_TEXT = TERMINAL_KIND_TEXT,
    FIELD_SECRET = TERMINAL_KIND_SECRET,
    FIELD_CHOICE = TERMINAL_KIND_CHOICE
} sheet_field_kind;

typedef struct sheet_cell {
    const char *text;
    sheet_role role;
} sheet_cell;

#define SHEET_CELLS 4

/** `text` is what the part says: a title, a paragraph, a label. The other members are those its kind has a use for. */
typedef struct sheet_part {
    sheet_part_kind kind;
    const char *id;
    const char *text;
    sheet_role role;
    sheet_cell cells[SHEET_CELLS];
    size_t cell_count;
    const char *about;
    int is_number;
    unsigned rank;
    sheet_field_kind field;
    const char *value;
    int is_held;
    /** A list of texts, NULL for none. It is not the sheet's and must outlive it. */
    const cJSON *choices;
    const char *help;
    const char *problem;
} sheet_part;

typedef enum sheet_move_kind { MOVE_BACK, MOVE_GO, MOVE_PLUGIN, MOVE_CHOOSE } sheet_move_kind;

/**
 * Leaves the page, opens `page`, one of these pages or for MOVE_PLUGIN one of the plugins' own, or tells the program that
 * `choice` is the answer to its question and then leaves.
 */
typedef struct sheet_move {
    sheet_move_kind kind;
    const char *page;
    forebay_pages_choice choice;
} sheet_move;

#define SHEET_MOVES 4

typedef struct sheet_block sheet_block;

typedef struct sheet {
    sheet_part *parts;
    size_t count;
    size_t capacity;
    sheet_move moves[SHEET_MOVES];
    size_t move_count;
    sheet_block *blocks;
    /** Those of the rows and the fields. */
    id_set ids;
    int failed;
} sheet;

void sheet_free(sheet *sheet);

/** A copy of the text that lives with the sheet; NULL for NULL, and an empty text once memory ran out. */
const char *sheet_copy(sheet *sheet, const char *text);

/** Room for a text of `length` bytes, ended there, that lives with the sheet; NULL once memory ran out. */
char *sheet_space(sheet *sheet, size_t length);

/** The first `length` bytes of the text, living with the sheet. */
const char *sheet_copy_start(sheet *sheet, const char *text, size_t length);

/** The parts, ended by NULL, one behind the other; it lives with the sheet and is never NULL. */
const char *sheet_joined(sheet *sheet, const char *first, ...);

/** The text with its first letter written large where it is one of a to z. */
const char *sheet_as_sentence(sheet *sheet, const char *text);

void sheet_title(sheet *sheet, const char *title);
void sheet_text(sheet *sheet, const char *text, sheet_role role);
void sheet_heading(sheet *sheet, const char *heading);

/** A column of the rows that follow; the one of the highest rank goes first where there is no room, one of 0 never. */
void sheet_column(sheet *sheet, const char *label, int is_number, unsigned rank);

/** A row, chosen by its id unless that is NULL or stands on the page already. */
sheet_part *sheet_row(sheet *sheet, const char *id, const char *label);
void sheet_cell_add(sheet *sheet, sheet_part *row, const char *text, sheet_role role);

/** A field without a value; one of kind FIELD_CHOICE takes a text among `choices`, or none. */
sheet_part *sheet_field(sheet *sheet, const char *id, const char *label, sheet_field_kind kind);
void sheet_search(sheet *sheet, const char *label);
void sheet_status(sheet *sheet, const char *status, sheet_role role);
void sheet_key(sheet *sheet, const char *key, const char *label);
void sheet_stand(sheet *sheet, const char *id);

void sheet_back(sheet *sheet);
void sheet_go(sheet *sheet, const char *page);
/** The plugin's own page, or the list of plugins for NULL. */
void sheet_go_to_plugin(sheet *sheet, const char *plugin);
/** Copies what the choice holds, and gives it its full id. */
void sheet_choose(sheet *sheet, const forebay_pages_choice *choice);

#endif

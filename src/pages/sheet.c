#include "pages/sheet.h"

#include <stdarg.h>
#include <string.h>

#include "spisor/allocation.h"

struct sheet_block {
    sheet_block *next;
    char text[1];
};

char *sheet_space(sheet *sheet, size_t length) {
    sheet_block *block = spisor_memory_allocate(sizeof(sheet_block) + length);
    if (block == NULL) {
        sheet->failed = 1;
        return NULL;
    }
    block->next = sheet->blocks;
    sheet->blocks = block;
    block->text[length] = '\0';
    return block->text;
}

void sheet_free(sheet *sheet) {
    while (sheet->blocks != NULL) {
        sheet_block *block = sheet->blocks;
        sheet->blocks = block->next;
        spisor_memory_release(block);
    }
    spisor_memory_release(sheet->parts);
    id_set_free(&sheet->ids);
    memset(sheet, 0, sizeof *sheet);
}

const char *sheet_copy(sheet *sheet, const char *text) {
    return text == NULL ? NULL : sheet_joined(sheet, text, NULL);
}

const char *sheet_copy_start(sheet *sheet, const char *text, size_t length) {
    char *copy = sheet_space(sheet, length);
    if (copy == NULL) {
        return "";
    }
    memcpy(copy, text, length);
    return copy;
}

const char *sheet_joined(sheet *sheet, const char *first, ...) {
    va_list parts;
    size_t length = 0;
    va_start(parts, first);
    for (const char *part = first; part != NULL; part = va_arg(parts, const char *)) {
        length += strlen(part);
    }
    va_end(parts);
    char *joined = sheet_space(sheet, length);
    if (joined == NULL) {
        return "";
    }
    size_t at = 0;
    va_start(parts, first);
    for (const char *part = first; part != NULL; part = va_arg(parts, const char *)) {
        size_t part_length = strlen(part);
        memcpy(joined + at, part, part_length);
        at += part_length;
    }
    va_end(parts);
    return joined;
}

const char *sheet_as_sentence(sheet *sheet, const char *text) {
    if (text[0] < 'a' || text[0] > 'z') {
        return sheet_copy(sheet, text);
    }
    const char large[2] = {(char)(text[0] - 'a' + 'A'), '\0'};
    return sheet_joined(sheet, large, text + 1, NULL);
}

/** @implNote Points at a part nobody reads once memory ran out, so a page is written without looking at each answer. */
static sheet_part *add(sheet *sheet, sheet_part_kind kind, const char *id, const char *text) {
    if (sheet->count == sheet->capacity) {
        size_t capacity = sheet->capacity == 0 ? 16 : sheet->capacity * 2;
        sheet_part *parts = spisor_memory_reallocate(sheet->parts, capacity * sizeof *parts);
        if (parts == NULL) {
            sheet->failed = 1;
            if (sheet->count == 0) {
                return NULL;
            }
            sheet->count--;
        } else {
            sheet->parts = parts;
            sheet->capacity = capacity;
        }
    }
    sheet_part *part = &sheet->parts[sheet->count++];
    memset(part, 0, sizeof *part);
    part->kind = kind;
    part->id = sheet_copy(sheet, id);
    part->text = sheet_copy(sheet, text);
    return part;
}

void sheet_title(sheet *sheet, const char *title) {
    add(sheet, PART_TITLE, NULL, title);
}

static void add_in_role(sheet *sheet, sheet_part_kind kind, const char *text, sheet_role role) {
    sheet_part *part = add(sheet, kind, NULL, text);
    if (part != NULL) {
        part->role = role;
    }
}

void sheet_text(sheet *sheet, const char *text, sheet_role role) {
    add_in_role(sheet, PART_TEXT, text, role);
}

void sheet_heading(sheet *sheet, const char *heading) {
    add(sheet, PART_HEADING, NULL, heading);
}

void sheet_column(sheet *sheet, const char *label, int is_number, unsigned rank) {
    sheet_part *part = add(sheet, PART_COLUMN, NULL, label);
    if (part != NULL) {
        part->is_number = is_number;
        part->rank = rank;
    }
}

/** Whether no row and no field before the part has its id, which is kept for those that follow. */
static int is_first_of_its_id(sheet *sheet, const sheet_part *part) {
    const id_set_added added = part == NULL || part->id == NULL ? ID_ADDED : id_set_add(&sheet->ids, part->id);
    sheet->failed |= added == ID_SET_OUT_OF_MEMORY;
    return added == ID_ADDED;
}

sheet_part *sheet_row(sheet *sheet, const char *id, const char *label) {
    sheet_part *part = add(sheet, PART_ROW, id, label);
    if (!is_first_of_its_id(sheet, part)) {
        part->id = NULL;
    }
    return part;
}

void sheet_cell_add(sheet *sheet, sheet_part *row, const char *text, sheet_role role) {
    if (row != NULL && row->cell_count < SHEET_CELLS) {
        row->cells[row->cell_count].text = sheet_copy(sheet, text);
        row->cells[row->cell_count++].role = role;
    }
}

sheet_part *sheet_field(sheet *sheet, const char *id, const char *label, sheet_field_kind kind) {
    sheet_part *part = add(sheet, PART_FIELD, id, label);
    is_first_of_its_id(sheet, part);
    if (part != NULL) {
        part->field = kind;
    }
    return part;
}

void sheet_search(sheet *sheet, const char *label) {
    add(sheet, PART_SEARCH, NULL, label);
}

void sheet_status(sheet *sheet, const char *status, sheet_role role) {
    add_in_role(sheet, PART_STATUS, status, role);
}

void sheet_key(sheet *sheet, const char *key, const char *label) {
    add(sheet, PART_KEY, key, label);
}

void sheet_stand(sheet *sheet, const char *id) {
    add(sheet, PART_STAND, id, NULL);
}

static void move(sheet *sheet, sheet_move made) {
    if (sheet->move_count < SHEET_MOVES) {
        sheet->moves[sheet->move_count++] = made;
    }
}

void sheet_back(sheet *sheet) {
    move(sheet, (sheet_move){.kind = MOVE_BACK});
}

void sheet_go(sheet *sheet, const char *page) {
    move(sheet, (sheet_move){.kind = MOVE_GO, .page = sheet_copy(sheet, page)});
}

void sheet_go_to_plugin(sheet *sheet, const char *plugin) {
    const char *page = plugin == NULL ? "plugins" : sheet_joined(sheet, "plugin/", plugin, NULL);
    move(sheet, (sheet_move){.kind = MOVE_PLUGIN, .page = page});
}

void sheet_choose(sheet *sheet, const forebay_pages_choice *choice) {
    forebay_pages_choice copy = SPISOR_INIT(forebay_pages_choice);
    copy.question = sheet_copy(sheet, choice->question);
    copy.id = sheet_joined(sheet, choice->provider, ":", choice->model, NULL);
    copy.name = sheet_copy(sheet, choice->name);
    copy.provider = sheet_copy(sheet, choice->provider);
    copy.model = sheet_copy(sheet, choice->model);
    move(sheet, (sheet_move){.kind = MOVE_CHOOSE, .choice = copy});
}

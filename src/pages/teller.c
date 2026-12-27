#include "pages/teller.h"

#include "cJSON.h"
#include "spisor/allocation.h"
#include "spisor/status.h"

static void tell_column(const terminal_writer *writer, const sheet_part *part) {
    terminal_column column = SPISOR_INIT(terminal_column);
    column.label = part->text;
    column.align = part->is_number ? TERMINAL_ALIGN_END : TERMINAL_ALIGN_START;
    column.rank = part->rank;
    writer->column(writer->context, &column);
}

static void tell_row(const terminal_writer *writer, const sheet_part *part) {
    terminal_cell cells[SHEET_CELLS];
    terminal_row row = SPISOR_INIT(terminal_row);
    for (size_t index = 0; index < part->cell_count; index++) {
        cells[index].text = part->cells[index].text;
        cells[index].role = part->cells[index].role;
    }
    row.id = part->id;
    row.label = part->text;
    row.cells = part->cell_count == 0 ? NULL : cells;
    row.cell_count = part->cell_count;
    row.about = part->about;
    writer->row(writer->context, &row);
}

/** The choices with one before them for none, so that nothing seems chosen that the user did not choose. */
static terminal_choice *choices_told(const cJSON *texts, size_t *count) {
    const cJSON *text = NULL;
    terminal_choice *choices = spisor_memory_allocate(((size_t)cJSON_GetArraySize(texts) + 1) * sizeof *choices);
    if (choices == NULL) {
        return NULL;
    }
    choices[0] = (terminal_choice){"", "not chosen"};
    *count = 1;
    cJSON_ArrayForEach(text, texts) {
        if (cJSON_IsString(text)) {
            choices[(*count)++] = (terminal_choice){text->valuestring, text->valuestring};
        }
    }
    return choices;
}

static void tell_field(const terminal_writer *writer, const sheet_part *part) {
    terminal_field field = SPISOR_INIT(terminal_field);
    terminal_choice *choices = NULL;
    field.id = part->id;
    field.label = part->text;
    field.kind = part->field;
    field.value = part->value;
    field.is_held = (uint32_t)part->is_held;
    field.help = part->help;
    field.problem = part->problem;
    if (part->field == FIELD_CHOICE) {
        choices = choices_told(part->choices, &field.choice_count);
        field.choices = choices;
        field.value = part->value == NULL ? "" : part->value;
        if (choices == NULL) {
            writer->status(writer->context, "Memory ran out, so a choice is missing here.", TERMINAL_ROLE_DANGER_TEXT);
            return;
        }
    }
    writer->field(writer->context, &field);
    spisor_memory_release(choices);
}

static void tell_part(const terminal_writer *writer, const sheet_part *part) {
    switch (part->kind) {
    case PART_TITLE:
        writer->title(writer->context, part->text, NULL);
        break;
    case PART_TEXT:
        writer->text(writer->context, part->text, part->role);
        break;
    case PART_HEADING:
        writer->heading(writer->context, part->text);
        break;
    case PART_COLUMN:
        tell_column(writer, part);
        break;
    case PART_ROW:
        tell_row(writer, part);
        break;
    case PART_FIELD:
        tell_field(writer, part);
        break;
    case PART_SEARCH:
        writer->search(writer->context, part->text);
        break;
    case PART_STATUS:
        writer->status(writer->context, part->text, part->role);
        break;
    case PART_KEY:
        writer->key(writer->context, part->id, part->text);
        break;
    case PART_STAND:
        writer->stand(writer->context, part->id);
        break;
    }
}

void teller_tell(const terminal_writer *writer, const sheet *sheet) {
    if (sheet->failed) {
        writer->title(writer->context, "Memory ran out", NULL);
        writer->text(writer->context, "This page could not be made. Close something else, then leave it and open it again.",
                     TERMINAL_ROLE_DANGER_TEXT);
        return;
    }
    for (size_t index = 0; index < sheet->count; index++) {
        tell_part(writer, &sheet->parts[index]);
    }
}

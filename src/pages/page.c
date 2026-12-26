#include "pages/page.h"

#include <string.h>

#include "pages/declared.h"
#include "pages/standing.h"

/** What the terminal library leaves of a wide column before it takes one away; only a very narrow window cuts more. */
#define SELDOM_CUT 16

const char *page_after(const char *text, const char *beginning) {
    size_t length = strlen(beginning);
    return strncmp(text, beginning, length) == 0 ? text + length : NULL;
}

page_place page_place_of(pages_state *pages, const char *text) {
    page_place place = {NULL, ""};
    const char *slash = strchr(text, '/');
    for (size_t index = 0; slash != NULL && index < pages->known.count; index++) {
        connector *each = &pages->known.connectors[index];
        if (strlen(each->id) == (size_t)(slash - text) && strncmp(each->id, text, (size_t)(slash - text)) == 0) {
            place.connector = each;
            place.rest = slash + 1;
        }
    }
    return place;
}

void page_tell_reading(const pages_state *pages, sheet *sheet) {
    if (pages->has_failed) {
        const char *why = pages->read_failure == NULL ? "memory ran out" : pages->read_failure;
        sheet_text(sheet, sheet_joined(sheet, "Your plugins could not be read: ", why, NULL), ROLE_DANGER);
    } else if (!pages->is_read) {
        sheet_text(sheet, "Reading which plugins are on.", ROLE_MUTED);
    }
}

void page_tell_connector(sheet *sheet, const connector *each) {
    standing stands = standing_of_connector(sheet, each);
    sheet_text(sheet, sheet_joined(sheet, declared_name(each->manifest), ": ", stands.text, NULL), stands.role);
}

void page_tell_missing(const pages_state *pages, sheet *sheet) {
    for (size_t index = 0; index < pages->known.count; index++) {
        const connector *each = &pages->known.connectors[index];
        if (each->asking != NULL || each->state == LISTING_FAILED) {
            page_tell_connector(sheet, each);
        }
    }
}

sheet_part *page_item_row(sheet *sheet, const connector *of, const cJSON *item, const char *indent) {
    const char *id = declared_text(item, "id");
    sheet_part *row = sheet_row(sheet, id == NULL ? NULL : sheet_joined(sheet, "item/", of->id, "/", id, NULL),
                                sheet_joined(sheet, indent, standing_name(item), NULL));
    const char *fix = declared_text(item, "fix");
    if (row != NULL && fix != NULL) {
        row->about = sheet_joined(sheet, "To do: ", fix, NULL);
    }
    return row;
}

void page_row_says(sheet *sheet, sheet_part *row, standing stands) {
    if (row != NULL) {
        const char *said = sheet_as_sentence(sheet, stands.text);
        row->about = row->about == NULL ? said : sheet_joined(sheet, said, "\n", row->about, NULL);
    }
}

static void say_when_long(sheet *sheet, sheet_part *row, standing stands) {
    if (strlen(stands.text) > SELDOM_CUT) {
        page_row_says(sheet, row, stands);
    }
}

void page_row_stands(sheet *sheet, sheet_part *row, standing stands) {
    sheet_cell_add(sheet, row, stands.text, stands.role);
    say_when_long(sheet, row, stands);
}

void page_item_stands(const pages_state *pages, sheet *sheet, sheet_part *row, const cJSON *item) {
    standing in_short = standing_of_item_in_short(sheet, &pages->clock, item);
    sheet_cell_add(sheet, row, in_short.text, in_short.role);
    say_when_long(sheet, row, standing_of_item(sheet, &pages->clock, item));
}

int page_leaves_credential_unsaid(const pages_state *pages, sheet *sheet, const cJSON *item) {
    const char *told = credential_of_item(item).in_full;
    return told != NULL && strstr(standing_of_item(sheet, &pages->clock, item).text, told) == NULL;
}

void page_item_says_credential(const pages_state *pages, sheet *sheet, sheet_part *row, const cJSON *item) {
    if (page_leaves_credential_unsaid(pages, sheet, item)) {
        credential_words words = credential_of_item(item);
        page_row_says(sheet, row, (standing){words.in_full, words.role});
    }
}

void page_item_credential(sheet *sheet, sheet_part *row, const cJSON *item) {
    credential_words words = credential_of_item(item);
    sheet_cell_add(sheet, row, words.in_short == NULL ? "" : words.in_short, words.role);
}

int page_follow_item(sheet *sheet, const char *row) {
    const char *item = page_after(row, "item/");
    if (item == NULL) {
        return 0;
    }
    sheet_go(sheet, sheet_joined(sheet, "provider/", item, NULL));
    return 1;
}

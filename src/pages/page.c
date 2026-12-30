#include "pages/page.h"

#include <string.h>

#include "pages/declared.h"
#include "pages/standing.h"

/** What the terminal library leaves of a wide column before it takes one away; only a very narrow window cuts more. */
#define SELDOM_CUT 16

/** Of a letter page_name_part writes as `%2F` or `%25`. */
#define ESCAPED_BYTES 3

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

const char *page_name_part(sheet *sheet, const char *id) {
    char *written = sheet_space(sheet, strlen(id) * ESCAPED_BYTES);
    char *end = written;
    if (written == NULL) {
        return "";
    }
    for (; *id != '\0'; id++) {
        if (*id == '/' || *id == '%') {
            memcpy(end, *id == '/' ? "%2F" : "%25", ESCAPED_BYTES);
            end += ESCAPED_BYTES;
        } else {
            *end++ = *id;
        }
    }
    *end = '\0';
    return written;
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

/** Whether it may still turn up, so that a page opened before its connector answered stays. */
static int may_come(const pages_state *pages, const connector *of) {
    return !pages->is_read || pages->is_reading || pages->has_failed ||
           (of != NULL && (of->asking != NULL || of->state == LISTING_FAILED));
}

void page_tell_absent(const pages_state *pages, sheet *sheet, const char *title, const connector *of) {
    sheet_title(sheet, title);
    page_tell_reading(pages, sheet);
    if (!may_come(pages, of)) {
        sheet_back(sheet);
    } else if (of != NULL) {
        page_tell_connector(sheet, of);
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

/**
 * @implNote What a plugin says itself is not told again in this page's words, which would say it twice. A missing key is
 * what the words of a problem are about, and beside any others it is news.
 */
static int is_said_already(const cJSON *item) {
    const char *credential = declared_text(item, "credential");
    const char *state = declared_text(item, "state");
    const int is_missing = credential != NULL && strcmp(credential, "missing") == 0;
    const int is_problem = state != NULL && strcmp(state, "problem") == 0;
    return standing_is_in_own_words(item) && (!is_missing || is_problem);
}

void page_item_says_credential(sheet *sheet, sheet_part *row, const cJSON *item) {
    credential_words words = credential_of_item(item);
    if (words.in_full != NULL && !is_said_already(item)) {
        page_row_says(sheet, row, (standing){words.in_full, words.role});
    }
}

/** @implNote The key of an item with accounts is that of any of them, which beside "Account 3 has no key" reads as wrong. */
static void tell_key(sheet *sheet, const cJSON *item) {
    const credential_words words = credential_of_item(item);
    if (words.in_short != NULL && declared_first_account(item) == NULL) {
        sheet_text(sheet, sheet_joined(sheet, "Key: ", words.in_short, NULL), words.role);
    }
}

void page_tell_item(const pages_state *pages, sheet *sheet, const cJSON *item) {
    const char *fix = declared_text(item, "fix");
    const standing stands = standing_of_item_in_full(sheet, &pages->clock, item);
    sheet_text(sheet, sheet_as_sentence(sheet, stands.text), stands.role);
    tell_key(sheet, item);
    if (fix != NULL) {
        sheet_text(sheet, sheet_joined(sheet, "To do: ", fix, NULL), ROLE_TEXT);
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

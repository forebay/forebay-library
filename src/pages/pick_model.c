#include <stdio.h>
#include <string.h>

#include "pages/declared.h"
#include "pages/offers.h"
#include "pages/page.h"
#include "pages/standing.h"
#include "spisor/allocation.h"

typedef struct listing_told {
    const pages_state *pages;
    sheet *sheet;
    size_t count;
    int has_sizes;
    int has_credentials;
} listing_told;

static int note_size(void *context, const offer *offer) {
    listing_told *told = context;
    told->count++;
    told->has_sizes |= offer->context > 0;
    told->has_credentials |= credential_of_item(offer->item).in_short != NULL;
    return 1;
}

static const char *size_told(sheet *sheet, double tokens) {
    char text[48];
    if (tokens == 0) {
        return "";
    }
    snprintf(text, sizeof text, "%.0f", tokens);
    return sheet_copy(sheet, text);
}

static void tell_standing(const listing_told *told, sheet_part *row, const cJSON *item) {
    standing in_short = {"its plugin does not say", ROLE_MUTED};
    standing in_full = in_short;
    if (item != NULL) {
        in_short = standing_of_item_in_short(told->sheet, &told->pages->clock, item);
        in_full = standing_of_item(told->sheet, &told->pages->clock, item);
    }
    sheet_cell_add(told->sheet, row, in_short.text, in_short.role);
    page_row_says(told->sheet, row, in_full);
}

static const char *size_said(sheet *sheet, double tokens) {
    return tokens == 0 ? "" : sheet_joined(sheet, ", ", size_told(sheet, tokens), " tokens at once", NULL);
}

/**
 * @implNote A narrow window takes whole columns away, so what stands in them is said beneath too: a key
 * that is there not beside the plugin's own words, one that is missing always, unless the words are those of a problem.
 */
static int tell_offer(void *context, const offer *offer) {
    listing_told *told = context;
    const char *service = offer->item == NULL ? declared_name(offer->of->manifest) : standing_name(offer->item);
    sheet_part *row = sheet_row(told->sheet, offers_row(told->sheet, offer), offer->name);
    if (row != NULL) {
        row->about = sheet_joined(told->sheet, offer->model, ", ", service, size_said(told->sheet, offer->context),
                                  NULL);
    }
    page_item_says_credential(told->sheet, row, offer->item);
    sheet_cell_add(told->sheet, row, service, ROLE_MUTED);
    tell_standing(told, row, offer->item);
    if (told->has_sizes) {
        sheet_cell_add(told->sheet, row, size_told(told->sheet, offer->context), ROLE_MUTED);
    }
    if (told->has_credentials) {
        page_item_credential(told->sheet, row, offer->item);
    }
    return 1;
}

static void tell_nothing(const pages_state *pages, sheet *sheet) {
    if (pages->is_read && !pages->has_failed) {
        sheet_text(sheet, "No model is on offer yet.", ROLE_MUTED);
        sheet_row(sheet, "add", "Add a provider");
    }
}

static int is_open(const pages_state *pages, const char *question) {
    return pages->question != NULL && strcmp(pages->question, question) == 0;
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    listing_told told = {pages, sheet, 0, 0, 0};
    if (!is_open(pages, rest)) {
        spisor_memory_release(pages->question);
        pages->question = spisor_memory_duplicate_text(rest);
        pages->is_answered = 0;
        sheet->failed |= pages->question == NULL;
    }
    sheet_title(sheet, "Pick a model");
    page_tell_reading(pages, sheet);
    page_tell_missing(pages, sheet);
    offers_each(pages, note_size, &told);
    if (told.count == 0) {
        tell_nothing(pages, sheet);
        return;
    }
    sheet_column(sheet, "Model", 0, 0);
    sheet_column(sheet, "Service", 0, 2);
    sheet_column(sheet, "How it stands", 0, 1);
    if (told.has_sizes) {
        sheet_column(sheet, "Tokens at once", 1, 3);
    }
    if (told.has_credentials) {
        sheet_column(sheet, "Key", 0, 4);
    }
    offers_each(pages, tell_offer, &told);
    sheet_search(sheet, "models");
}

typedef struct choice {
    sheet *sheet;
    const char *row;
    const char *question;
    int is_found;
} choice;

static int choose(void *context, const offer *offer) {
    choice *made = context;
    if (strcmp(offers_row(made->sheet, offer), made->row) != 0) {
        return 1;
    }
    made->is_found = 1;
    const forebay_pages_choice picked = {.question = made->question, .name = offer->name, .provider = offer->provider,
                                         .model = offer->model};
    sheet_choose(made->sheet, &picked);
    return 0;
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    choice made = {sheet, row, rest, 0};
    if (!is_open(pages, rest) || pages->is_answered) {
        return;
    }
    if (strcmp(row, "add") == 0) {
        sheet_go(sheet, ADD_PAGE_NAME);
        return;
    }
    offers_each(pages, choose, &made);
    pages->is_answered = made.is_found && !sheet->failed;
}

static void left(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    spisor_memory_release(pages->question);
    pages->question = NULL;
    spisor_mutex_unlock(&pages->mutex);
}

const page_kind PICK_MODEL_PAGE = {"pick/", tell, chosen, NULL, left};

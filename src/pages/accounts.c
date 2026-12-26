#include <stdio.h>

#include "pages/declared.h"
#include "pages/page.h"
#include "pages/standing.h"

/** More rows than anybody reads, and few enough that the page is told at once. */
#define MOST_ROWS 500

typedef struct accounts_told {
    const pages_state *pages;
    sheet *sheet;
    /** The item whose accounts alone are told, NULL for every account there is. */
    const cJSON *only;
    size_t count;
    size_t row_count;
    int has_credentials;
} accounts_told;

/** One account: `item` itself, or `account` of those behind it. */
typedef struct account_place {
    const connector *of;
    const cJSON *item;
    const cJSON *account;
} account_place;

static void accounts_of_item(accounts_told *told, void (*each)(accounts_told *told, const account_place *place),
                             const connector *of, const cJSON *item) {
    const cJSON *accounts = declared_accounts(item);
    account_place place = {of, item, accounts == NULL ? NULL : accounts->child};
    do {
        each(told, &place);
        place.account = place.account == NULL ? NULL : place.account->next;
    } while (place.account != NULL);
}

/** Calls `each` with every account that is told of, connector by connector. */
static void accounts_each(accounts_told *told, void (*each)(accounts_told *told, const account_place *place)) {
    for (size_t index = 0; index < told->pages->known.count; index++) {
        const connector *of = &told->pages->known.connectors[index];
        const cJSON *item = NULL;
        cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(of->listing, "items")) {
            if (told->only == NULL || told->only == item) {
                accounts_of_item(told, each, of, item);
            }
        }
    }
}

static void note(accounts_told *told, const account_place *place) {
    told->count++;
    told->has_credentials |= credential_of_item(place->account == NULL ? place->item : place->account).in_short != NULL;
}

/** The row of an account behind an item, named as its page is; NULL for one without an id or whose item has none. */
static const char *row_of(sheet *sheet, const account_place *place) {
    const char *item = declared_text(place->item, "id");
    const char *account = declared_text(place->account, "id");
    return item == NULL || account == NULL ? NULL
                                           : sheet_joined(sheet, ACCOUNT_PAGE_BEGINNING, place->of->id, "/",
                                                          page_name_part(sheet, item), "/", account, NULL);
}

/** @implNote A narrow window takes the column away that says whose the account is, so it is said beneath too. */
static const char *about_account(const accounts_told *told, const account_place *place) {
    const char *fix = declared_text(place->account, "fix");
    const char *to_do = fix == NULL ? NULL : sheet_joined(told->sheet, "To do: ", fix, NULL);
    if (told->only != NULL) {
        return to_do;
    }
    return sheet_joined(told->sheet, standing_name(place->item), ", ", declared_name(place->of->manifest),
                        to_do == NULL ? NULL : "\n", to_do, NULL);
}

static sheet_part *account_row(const accounts_told *told, const account_place *place) {
    sheet_part *row = sheet_row(told->sheet, row_of(told->sheet, place), standing_name(place->account));
    if (row != NULL) {
        row->about = about_account(told, place);
    }
    if (told->only == NULL) {
        sheet_cell_add(told->sheet, row, standing_name(place->item), ROLE_MUTED);
    }
    return row;
}

static sheet_part *item_row(sheet *sheet, const account_place *place) {
    sheet_part *row = page_item_row(sheet, place->of, place->item, "");
    sheet_cell_add(sheet, row, declared_name(place->of->manifest), ROLE_MUTED);
    return row;
}

static void tell_account(accounts_told *told, const account_place *place) {
    if (told->row_count == MOST_ROWS) {
        return;
    }
    told->row_count++;
    const cJSON *shown = place->account == NULL ? place->item : place->account;
    sheet_part *row = place->account == NULL ? item_row(told->sheet, place) : account_row(told, place);
    page_item_says_credential(told->sheet, row, shown);
    page_item_stands(told->pages, told->sheet, row, shown);
    if (told->has_credentials) {
        page_item_credential(told->sheet, row, shown);
    }
}

/** Said above the rows, since nobody scrolls to the end of a long list to learn that it is none. */
static void tell_cut(const accounts_told *told) {
    char text[96];
    if (told->count > MOST_ROWS) {
        snprintf(text, sizeof text, "The first %d of %zu are shown, and the search finds no other.", MOST_ROWS, told->count);
        sheet_text(told->sheet, text, ROLE_WARNING);
    }
}

static void tell_accounts(accounts_told *told) {
    accounts_each(told, note);
    tell_cut(told);
    sheet_column(told->sheet, "Account", 0, 0);
    if (told->only == NULL) {
        sheet_column(told->sheet, "Of", 0, 1);
    }
    sheet_column(told->sheet, "How it stands", 0, 0);
    if (told->has_credentials) {
        sheet_column(told->sheet, "Key", 0, 2);
    }
    accounts_each(told, tell_account);
    if (told->count > 0) {
        sheet_search(told->sheet, "accounts");
    }
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    (void)rest;
    accounts_told told = {pages, sheet, NULL, 0, 0, 0};
    sheet_title(sheet, "Accounts");
    page_tell_reading(pages, sheet);
    page_tell_missing(pages, sheet);
    tell_accounts(&told);
    if (told.count == 0 && pages->is_read && !pages->has_failed) {
        sheet_text(sheet, "No account is known yet.", ROLE_MUTED);
    }
}

static void tell_of_item(pages_state *pages, sheet *sheet, const char *rest) {
    const page_place place = page_place_of(pages, rest);
    const cJSON *item = place.connector == NULL ? NULL : declared_item(place.connector->listing, place.rest);
    if (declared_accounts(item) == NULL) {
        page_tell_absent(pages, sheet, "Accounts", place.connector);
        return;
    }
    accounts_told told = {pages, sheet, item, 0, 0, 0};
    sheet_title(sheet, sheet_joined(sheet, "Accounts of ", standing_name(item), NULL));
    tell_accounts(&told);
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    (void)pages;
    (void)rest;
    if (!page_follow_item(sheet, row) && page_after(row, ACCOUNT_PAGE_BEGINNING) != NULL) {
        sheet_go(sheet, row);
    }
}

const page_kind ACCOUNTS_PAGE = {ACCOUNTS_PAGE_NAME, tell, chosen, NULL, NULL};
const page_kind ITEM_ACCOUNTS_PAGE = {ITEM_ACCOUNTS_PAGE_BEGINNING, tell_of_item, chosen, NULL, NULL};

#include <string.h>

#include "pages/declared.h"
#include "pages/page.h"
#include "pages/standing.h"

typedef struct accounts_told {
    const pages_state *pages;
    sheet *sheet;
    size_t count;
    int has_credentials;
} accounts_told;

/** One account: `item` itself, or `account` of those behind it. */
typedef struct account_place {
    const connector *of;
    const cJSON *item;
    const cJSON *account;
} account_place;

/** Calls `each` with every account, connector by connector, until it answers 0. */
static void accounts_each(const pages_state *pages, int (*each)(void *context, const account_place *place), void *context) {
    for (size_t index = 0; index < pages->known.count; index++) {
        const connector *of = &pages->known.connectors[index];
        const cJSON *item = NULL;
        cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(of->listing, "items")) {
            const cJSON *accounts = declared_accounts(item);
            const cJSON *account = accounts == NULL ? NULL : accounts->child;
            do {
                const account_place place = {of, item, account};
                if (!each(context, &place)) {
                    return;
                }
                account = account == NULL ? NULL : account->next;
            } while (account != NULL);
        }
    }
}

static int note_credential(void *context, const account_place *place) {
    accounts_told *told = context;
    told->has_credentials |= credential_of_item(place->account == NULL ? place->item : place->account).in_short != NULL;
    return 1;
}

/** The row of an account behind an item, NULL for one without an id or whose item has none. */
static const char *row_of(sheet *sheet, const account_place *place) {
    const char *item = declared_text(place->item, "id");
    const char *account = declared_text(place->account, "id");
    return item == NULL || account == NULL
               ? NULL
               : sheet_joined(sheet, "account/", place->of->id, "/", item, "/", account, NULL);
}

/** @implNote A narrow window takes the column away that says whose the account is, so it is said beneath too. */
static sheet_part *account_row(sheet *sheet, const account_place *place) {
    const char *service = standing_name(place->item);
    const char *fix = declared_text(place->account, "fix");
    sheet_part *row = sheet_row(sheet, row_of(sheet, place), standing_name(place->account));
    if (row != NULL) {
        row->about = sheet_joined(sheet, service, ", ", declared_name(place->of->manifest), fix == NULL ? NULL : "\nTo do: ",
                                  fix, NULL);
    }
    sheet_cell_add(sheet, row, service, ROLE_MUTED);
    return row;
}

static sheet_part *item_row(sheet *sheet, const account_place *place) {
    sheet_part *row = page_item_row(sheet, place->of, place->item, "");
    sheet_cell_add(sheet, row, declared_name(place->of->manifest), ROLE_MUTED);
    return row;
}

static int tell_account(void *context, const account_place *place) {
    accounts_told *told = context;
    const cJSON *shown = place->account == NULL ? place->item : place->account;
    sheet_part *row = place->account == NULL ? item_row(told->sheet, place) : account_row(told->sheet, place);
    page_item_says_credential(told->pages, told->sheet, row, shown);
    page_item_stands(told->pages, told->sheet, row, shown);
    if (told->has_credentials) {
        page_item_credential(told->sheet, row, shown);
    }
    told->count++;
    return 1;
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    (void)rest;
    accounts_told told = {pages, sheet, 0, 0};
    sheet_title(sheet, "Accounts");
    page_tell_reading(pages, sheet);
    page_tell_missing(pages, sheet);
    accounts_each(pages, note_credential, &told);
    sheet_column(sheet, "Account", 0, 0);
    sheet_column(sheet, "Of", 0, 1);
    sheet_column(sheet, "How it stands", 0, 0);
    if (told.has_credentials) {
        sheet_column(sheet, "Key", 0, 2);
    }
    accounts_each(pages, tell_account, &told);
    if (told.count > 0) {
        sheet_search(sheet, "accounts");
    } else if (pages->is_read && !pages->has_failed) {
        sheet_text(sheet, "No account is known yet.", ROLE_MUTED);
    }
}

typedef struct account_choice {
    sheet *sheet;
    const char *row;
} account_choice;

static int follow(void *context, const account_place *place) {
    const account_choice *choice = context;
    const char *row = place->account == NULL ? NULL : row_of(choice->sheet, place);
    if (row == NULL || strcmp(row, choice->row) != 0) {
        return 1;
    }
    sheet_go(choice->sheet, sheet_joined(choice->sheet, "provider/", place->of->id, "/", declared_text(place->item, "id"), NULL));
    return 0;
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    (void)rest;
    account_choice choice = {sheet, row};
    if (!page_follow_item(sheet, row)) {
        accounts_each(pages, follow, &choice);
    }
}

const page_kind ACCOUNTS_PAGE = {ACCOUNTS_PAGE_NAME, tell, chosen, NULL, NULL};

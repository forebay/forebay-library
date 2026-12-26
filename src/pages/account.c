#include "pages/declared.h"
#include "pages/item_actions.h"
#include "pages/page.h"
#include "pages/standing.h"

/** The account a page's name leads to; `account` is NULL when it is not listed. */
typedef struct account_found {
    const connector *of;
    const cJSON *item;
    const cJSON *account;
} account_found;

static account_found find(pages_state *pages, sheet *sheet, const char *name) {
    const page_place place = page_place_of(pages, name);
    account_found found = {place.connector, NULL, NULL};
    if (place.connector == NULL) {
        return found;
    }
    cJSON_ArrayForEach(found.item, cJSON_GetObjectItemCaseSensitive(place.connector->listing, "items")) {
        const char *item = declared_text(found.item, "id");
        const char *account = item == NULL ? NULL : page_after(place.rest, page_name_part(sheet, item));
        if (account != NULL && account[0] == '/') {
            found.account = declared_account(found.item, account + 1);
            return found;
        }
    }
    return found;
}

/** @implNote An action declares an input for its item and none for an account, so it is said that it is not told. */
static void tell_actions(sheet *sheet, const account_found *found) {
    sheet_heading(sheet, "");
    size_t count = item_actions_tell(sheet, found->of, found->item, 0);
    sheet_heading(sheet, "");
    count += item_actions_tell(sheet, found->of, found->item, 1);
    if (count > 0) {
        sheet_text(sheet,
                   sheet_joined(sheet, "These begin at ", standing_name(found->item),
                                " and are not told which account you chose.", NULL),
                   ROLE_MUTED);
    }
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    const account_found found = find(pages, sheet, rest);
    if (found.account == NULL) {
        page_tell_absent(pages, sheet, "Account", found.of);
        return;
    }
    sheet_title(sheet, standing_name(found.account));
    sheet_text(sheet, sheet_joined(sheet, standing_name(found.item), ", ", declared_name(found.of->manifest), NULL),
               ROLE_MUTED);
    page_tell_item(pages, sheet, found.account);
    tell_actions(sheet, &found);
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    const account_found found = find(pages, sheet, rest);
    if (found.account != NULL) {
        item_actions_follow(pages, sheet, found.of, found.item, row);
    }
}

const page_kind ACCOUNT_PAGE = {ACCOUNT_PAGE_BEGINNING, tell, chosen, NULL, NULL};

#include "pages/declared.h"
#include "pages/page.h"
#include "pages/standing.h"

static size_t tell_accounts_of(const pages_state *pages, sheet *sheet, const connector *each) {
    const cJSON *item = NULL;
    size_t count = 0;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(each->listing, "items")) {
        sheet_part *row = page_item_row(sheet, each, item, "");
        standing stands = standing_of_item(sheet, &pages->clock, item);
        sheet_cell_add(sheet, row, declared_name(each->manifest), ROLE_MUTED);
        sheet_cell_add(sheet, row, stands.text, stands.role);
        count++;
    }
    return count;
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    (void)rest;
    size_t count = 0;
    sheet_title(sheet, "Accounts");
    page_tell_reading(pages, sheet);
    page_tell_missing(pages, sheet);
    sheet_column(sheet, "Account", 0, 0);
    sheet_column(sheet, "Of", 0, 1);
    sheet_column(sheet, "How it stands", 0, 0);
    for (size_t index = 0; index < pages->known.count; index++) {
        count += tell_accounts_of(pages, sheet, &pages->known.connectors[index]);
    }
    if (count > 0) {
        sheet_search(sheet, "accounts");
    } else if (pages->is_read && !pages->has_failed) {
        sheet_text(sheet, "No account is known yet.", ROLE_MUTED);
    }
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    (void)pages;
    (void)rest;
    page_follow_item(sheet, row);
}

const page_kind ACCOUNTS_PAGE = {ACCOUNTS_PAGE_NAME, tell, chosen, NULL, NULL};

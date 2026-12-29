#include <stdio.h>
#include <string.h>

#include "pages/declared.h"
#include "pages/item_actions.h"
#include "pages/page.h"
#include "pages/standing.h"

#define PLUGIN_ROW "plugin"
#define ACCOUNTS_ROW "accounts"

static void tell_models(sheet *sheet, const connector *of, const char *id) {
    char text[64];
    const cJSON *model = NULL;
    int count = 0;
    cJSON_ArrayForEach(model, cJSON_GetObjectItemCaseSensitive(of->listing, "models")) {
        const char *served_by = declared_text(model, "item");
        count += served_by != NULL && strcmp(served_by, id) == 0;
    }
    if (count > 0) {
        snprintf(text, sizeof text, "Offers %d %s.", count, count == 1 ? "model" : "models");
        sheet_text(sheet, text, ROLE_MUTED);
    }
}

static void tell_accounts(sheet *sheet, const cJSON *item) {
    char label[48];
    int count = 0;
    for (const cJSON *account = declared_first_account(item); account != NULL; account = declared_next_account(account)) {
        count++;
    }
    if (count > 0) {
        snprintf(label, sizeof label, count == 1 ? "Its account" : "Its %d accounts", count);
        sheet_row(sheet, ACCOUNTS_ROW, label);
    }
}

static void tell_item(const pages_state *pages, sheet *sheet, const connector *of, const cJSON *item) {
    sheet_title(sheet, standing_name(item));
    page_tell_item(pages, sheet, item);
    tell_models(sheet, of, declared_text(item, "id"));
    sheet_heading(sheet, "");
    item_actions_tell(sheet, of, item, 0);
    tell_accounts(sheet, item);
    if (pages->plugin_pages != NULL) {
        sheet_row(sheet, PLUGIN_ROW, sheet_joined(sheet, "Its plugin, ", declared_name(of->manifest), NULL));
    }
    sheet_heading(sheet, "");
    item_actions_tell(sheet, of, item, 1);
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    page_place place = page_place_of(pages, rest);
    const cJSON *item = place.connector == NULL ? NULL : declared_item(place.connector->listing, place.rest);
    if (item != NULL) {
        tell_item(pages, sheet, place.connector, item);
    } else {
        page_tell_absent(pages, sheet, "Provider", place.connector);
    }
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    page_place place = page_place_of(pages, rest);
    const cJSON *item = place.connector == NULL ? NULL : declared_item(place.connector->listing, place.rest);
    if (item == NULL) {
        return;
    }
    if (strcmp(row, PLUGIN_ROW) == 0) {
        sheet_go_to_plugin(sheet, place.connector->id);
    } else if (strcmp(row, ACCOUNTS_ROW) == 0) {
        sheet_go(sheet, sheet_joined(sheet, ITEM_ACCOUNTS_PAGE_BEGINNING, rest, NULL));
    } else {
        item_actions_follow(pages, sheet, place.connector, item, row);
    }
}

const page_kind PROVIDER_PAGE = {"provider/", tell, chosen, NULL, NULL};

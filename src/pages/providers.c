#include <stdio.h>
#include <string.h>

#include "pages/declared.h"
#include "pages/page.h"
#include "pages/standing.h"

#define ADD_ROW "add"
#define ACCOUNTS_ROW "accounts"
#define PLUGINS_ROW "plugins"

static void tell_items(const pages_state *pages, sheet *sheet, const connector *each) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(each->listing, "items")) {
        sheet_part *row = page_item_row(sheet, each, item, "  ");
        standing stands = standing_of_item(sheet, &pages->clock, item);
        sheet_cell_add(sheet, row, stands.text, stands.role);
    }
}

static void tell_connector(const pages_state *pages, sheet *sheet, const connector *each) {
    sheet_part *row = sheet_row(sheet, sheet_joined(sheet, "connector/", each->id, NULL), declared_name(each->manifest));
    standing stands = standing_of_connector(sheet, each);
    sheet_cell_add(sheet, row, stands.text, stands.role);
    tell_items(pages, sheet, each);
}

static void tell_problems(const pages_state *pages, sheet *sheet) {
    char count[64];
    if (pages->known.problem_count == 0) {
        return;
    }
    snprintf(count, sizeof count, "%zu", pages->known.problem_count);
    const char *id = pages->plugin_pages == NULL ? NULL : PLUGINS_ROW;
    sheet_part *row = sheet_row(sheet, id, "Plugins that are on and cannot run");
    sheet_cell_add(sheet, row, count, ROLE_DANGER);
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    (void)rest;
    sheet_title(sheet, "Providers");
    page_tell_reading(pages, sheet);
    if (pages->is_read && !pages->has_failed && pages->known.count == 0) {
        sheet_text(sheet, "No plugin that reaches a model is on yet.", ROLE_TEXT);
    }
    sheet_column(sheet, "Provider", 0, 0);
    sheet_column(sheet, "How it stands", 0, 0);
    for (size_t index = 0; index < pages->known.count; index++) {
        tell_connector(pages, sheet, &pages->known.connectors[index]);
    }
    sheet_heading(sheet, "");
    sheet_row(sheet, ADD_ROW, "Add a provider");
    sheet_row(sheet, ACCOUNTS_ROW, "Every account");
    tell_problems(pages, sheet);
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    (void)rest;
    const char *plugin = page_after(row, "connector/");
    if (page_follow_item(sheet, row)) {
        return;
    }
    if (plugin != NULL && pages->plugin_pages != NULL) {
        sheet_go_to_plugin(sheet, plugin);
    } else if (strcmp(row, PLUGINS_ROW) == 0) {
        sheet_go_to_plugin(sheet, NULL);
    } else if (strcmp(row, ADD_ROW) == 0) {
        sheet_go(sheet, ADD_PAGE_NAME);
    } else if (strcmp(row, ACCOUNTS_ROW) == 0) {
        sheet_go(sheet, ACCOUNTS_PAGE_NAME);
    }
}

const page_kind PROVIDERS_PAGE = {"providers", tell, chosen, NULL, NULL};

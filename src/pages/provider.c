#include <stdio.h>
#include <string.h>

#include "pages/declared.h"
#include "pages/flow.h"
#include "pages/page.h"
#include "pages/standing.h"

#define PLUGIN_ROW "plugin"
#define ACTION_ROW "action/"
#define ACCOUNTS_ROW "accounts"

static int destroys(const cJSON *action) {
    const char *tone = declared_text(action, "tone");
    return tone != NULL && strcmp(tone, "danger") == 0;
}

static void tell_actions(sheet *sheet, const connector *of, const cJSON *item, int destroying) {
    const cJSON *action = NULL;
    cJSON_ArrayForEach(action, cJSON_GetObjectItemCaseSensitive(of->manifest, "actions")) {
        if (destroys(action) == destroying && declared_is_for(action, declared_text(item, "state"))) {
            const char *id = sheet_joined(sheet, ACTION_ROW, action->string, NULL);
            sheet_part *row = sheet_row(sheet, id, declared_label(action));
            if (row != NULL) {
                row->about = sheet_copy(sheet, declared_text(action, "note"));
            }
        }
    }
}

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

static void tell_credential(const pages_state *pages, sheet *sheet, const cJSON *item) {
    if (page_leaves_credential_unsaid(pages, sheet, item)) {
        credential_words words = credential_of_item(item);
        sheet_text(sheet, sheet_as_sentence(sheet, words.in_full), words.role);
    }
}

static void tell_accounts(sheet *sheet, const cJSON *item) {
    char label[48];
    const cJSON *accounts = declared_accounts(item);
    if (accounts != NULL) {
        int count = cJSON_GetArraySize(accounts);
        snprintf(label, sizeof label, count == 1 ? "Its account" : "Its %d accounts", count);
        sheet_row(sheet, ACCOUNTS_ROW, label);
    }
}

static void tell_item(const pages_state *pages, sheet *sheet, const connector *of, const cJSON *item) {
    const char *fix = declared_text(item, "fix");
    standing stands = standing_of_item(sheet, &pages->clock, item);
    sheet_title(sheet, standing_name(item));
    sheet_text(sheet, sheet_as_sentence(sheet, stands.text), stands.role);
    tell_credential(pages, sheet, item);
    if (fix != NULL) {
        sheet_text(sheet, sheet_joined(sheet, "To do: ", fix, NULL), ROLE_TEXT);
    }
    tell_models(sheet, of, declared_text(item, "id"));
    sheet_heading(sheet, "");
    tell_actions(sheet, of, item, 0);
    tell_accounts(sheet, item);
    if (pages->plugin_pages != NULL) {
        sheet_row(sheet, PLUGIN_ROW, sheet_joined(sheet, "Its plugin, ", declared_name(of->manifest), NULL));
    }
    sheet_heading(sheet, "");
    tell_actions(sheet, of, item, 1);
}

/** Whether the item may still turn up, so that a page opened before its connector answered stays. */
static int may_come(const pages_state *pages, const connector *of) {
    return !pages->is_read || pages->is_reading || pages->has_failed ||
           (of != NULL && (of->asking != NULL || of->state == LISTING_FAILED));
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    page_place place = page_place_of(pages, rest);
    const cJSON *item = place.connector == NULL ? NULL : declared_item(place.connector->listing, place.rest);
    if (item != NULL) {
        tell_item(pages, sheet, place.connector, item);
        return;
    }
    sheet_title(sheet, "Provider");
    page_tell_reading(pages, sheet);
    if (!may_come(pages, place.connector)) {
        sheet_back(sheet);
    } else if (place.connector != NULL) {
        page_tell_connector(sheet, place.connector);
    }
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    page_place place = page_place_of(pages, rest);
    const char *action = page_after(row, ACTION_ROW);
    const cJSON *item = place.connector == NULL ? NULL : declared_item(place.connector->listing, place.rest);
    if (item == NULL) {
        return;
    }
    if (strcmp(row, PLUGIN_ROW) == 0) {
        sheet_go_to_plugin(sheet, place.connector->id);
    } else if (strcmp(row, ACCOUNTS_ROW) == 0) {
        sheet_go(sheet, ACCOUNTS_PAGE_NAME);
    } else if (action != NULL && flow_begin(pages, place.connector, action, item, NULL)) {
        sheet_go(sheet, ACTION_PAGE_NAME);
    }
}

const page_kind PROVIDER_PAGE = {"provider/", tell, chosen, NULL, NULL};

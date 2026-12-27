#include <string.h>

#include "pages/declared.h"
#include "pages/flow.h"
#include "pages/page.h"
#include "pages/standing.h"

#define READY_ROW "ready/"
#define ACTION_ROW "action/"
#define PLUGIN_ROW "plugin/"

/** Whether the action stands for itself: it neither runs on an item nor lists them. */
static int stands_alone(const cJSON *action) {
    return declared_text(action, "item") == NULL && declared_text(action, "answers") == NULL;
}

static void tell_entries(sheet *sheet, const connector *of, const cJSON *action) {
    const cJSON *ready = cJSON_GetObjectItemCaseSensitive(action, "ready");
    const cJSON *entry = NULL;
    const char *problem = declared_text(ready, "problem");
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(ready, "entries")) {
        const char *id = declared_text(entry, "id");
        const char *said = declared_text(entry, "said");
        const char *adds = declared_added_by(action, entry);
        int is_added = adds != NULL && declared_item(of->listing, adds) != NULL;
        if (id != NULL) {
            sheet_part *row = sheet_row(sheet, sheet_joined(sheet, READY_ROW, of->id, "/", action->string, "/", id, NULL),
                                        standing_name(entry));
            sheet_cell_add(sheet, row, is_added ? "added already" : said == NULL ? "" : said,
                           is_added ? ROLE_SUCCESS : ROLE_MUTED);
        }
    }
    if (problem != NULL) {
        sheet_part *row = sheet_row(sheet, NULL, declared_name(of->manifest));
        sheet_cell_add(sheet, row, problem, ROLE_DANGER);
    }
}

static void tell_action(sheet *sheet, const connector *of, const cJSON *action) {
    const char *id = sheet_joined(sheet, ACTION_ROW, of->id, "/", action->string, NULL);
    sheet_part *row = sheet_row(sheet, id, declared_label(action));
    sheet_cell_add(sheet, row, declared_name(of->manifest), ROLE_MUTED);
    if (row != NULL) {
        row->about = sheet_copy(sheet, declared_text(action, "note"));
    }
}

typedef void (*action_teller)(sheet *sheet, const connector *of, const cJSON *action);

static void tell_actions(const pages_state *pages, sheet *sheet, action_teller tell_one) {
    for (size_t index = 0; index < pages->known.count; index++) {
        const connector *of = &pages->known.connectors[index];
        const cJSON *action = NULL;
        cJSON_ArrayForEach(action, cJSON_GetObjectItemCaseSensitive(of->manifest, "actions")) {
            if (stands_alone(action)) {
                tell_one(sheet, of, action);
            }
        }
    }
}

static const char *what_it_takes(const cJSON *plugin) {
    return declared_is_set(plugin, "switchedOff") ? "its plugin is switched off" : "its plugin is not on yet";
}

/** What a plugin that is not on would offer; the row leads to its page, where it is switched on or installed. */
static void tell_offered(const pages_state *pages, sheet *sheet, const cJSON *plugin) {
    const char *id = declared_text(plugin, "id");
    const char *name = declared_text(plugin, "displayName");
    const cJSON *entry = NULL;
    const char *leads = pages->plugin_pages == NULL ? NULL : sheet_joined(sheet, PLUGIN_ROW, id, NULL);
    sheet_part *row = sheet_row(sheet, leads, name == NULL ? id : name);
    sheet_cell_add(sheet, row, what_it_takes(plugin), ROLE_MUTED);
    cJSON_ArrayForEach(entry, cJSON_GetObjectItemCaseSensitive(plugin, "ready")) {
        const char *ready = declared_text(entry, "id");
        row = ready == NULL ? NULL
                            : sheet_row(sheet, leads == NULL ? NULL : sheet_joined(sheet, leads, "/", ready, NULL),
                                        sheet_joined(sheet, "  ", standing_name(entry), NULL));
        sheet_cell_add(sheet, row, what_it_takes(plugin), ROLE_MUTED);
    }
}

static void tell(pages_state *pages, sheet *sheet, const char *rest) {
    const cJSON *plugin = NULL;
    (void)rest;
    sheet_title(sheet, "Add a provider");
    page_tell_reading(pages, sheet);
    sheet_column(sheet, "Provider", 0, 0);
    sheet_column(sheet, "", 0, 1);
    tell_actions(pages, sheet, tell_entries);
    tell_actions(pages, sheet, tell_action);
    cJSON_ArrayForEach(plugin, pages->known.offered) {
        tell_offered(pages, sheet, plugin);
    }
    sheet_search(sheet, "providers");
}

static const cJSON *action_before_slash(const connector *of, const char *rest, const char **after) {
    const cJSON *action = NULL;
    cJSON_ArrayForEach(action, cJSON_GetObjectItemCaseSensitive(of->manifest, "actions")) {
        const char *behind = page_after(rest, action->string);
        if (behind != NULL && behind[0] == '/') {
            *after = behind + 1;
            return action;
        }
    }
    return NULL;
}

static int begin_ready(pages_state *pages, const char *place_text) {
    page_place place = page_place_of(pages, place_text);
    const char *entry = NULL;
    const cJSON *action = place.connector == NULL ? NULL : action_before_slash(place.connector, place.rest, &entry);
    const cJSON *picked = action == NULL ? NULL : declared_ready(action, entry);
    return picked != NULL && flow_begin(pages, place.connector, action->string, NULL, picked);
}

static int begin_action(pages_state *pages, const char *place_text) {
    page_place place = page_place_of(pages, place_text);
    return place.connector != NULL && flow_begin(pages, place.connector, place.rest, NULL, NULL);
}

static void chosen(pages_state *pages, sheet *sheet, const char *rest, const char *row) {
    const char *ready = page_after(row, READY_ROW);
    const char *action = page_after(row, ACTION_ROW);
    const char *plugin = page_after(row, PLUGIN_ROW);
    (void)rest;
    if (plugin != NULL) {
        sheet_go_to_plugin(sheet, sheet_copy_start(sheet, plugin, strcspn(plugin, "/")));
    } else if ((ready != NULL && begin_ready(pages, ready)) || (action != NULL && begin_action(pages, action))) {
        sheet_go(sheet, ACTION_PAGE_NAME);
    }
}

const page_kind ADD_PAGE = {ADD_PAGE_NAME, tell, chosen, NULL, NULL};

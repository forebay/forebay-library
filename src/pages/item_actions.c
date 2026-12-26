#include "pages/item_actions.h"

#include <string.h>

#include "pages/declared.h"
#include "pages/flow.h"
#include "pages/page.h"

#define ACTION_ROW "action/"

static int destroys(const cJSON *action) {
    const char *tone = declared_text(action, "tone");
    return tone != NULL && strcmp(tone, "danger") == 0;
}

size_t item_actions_tell(sheet *sheet, const connector *of, const cJSON *item, int destroying) {
    const cJSON *action = NULL;
    size_t count = 0;
    cJSON_ArrayForEach(action, cJSON_GetObjectItemCaseSensitive(of->manifest, "actions")) {
        if (destroys(action) == destroying && declared_is_for(action, declared_text(item, "state"))) {
            const char *id = sheet_joined(sheet, ACTION_ROW, action->string, NULL);
            sheet_part *row = sheet_row(sheet, id, declared_label(action));
            if (row != NULL) {
                row->about = sheet_copy(sheet, declared_text(action, "note"));
            }
            count++;
        }
    }
    return count;
}

void item_actions_follow(pages_state *pages, sheet *sheet, const connector *of, const cJSON *item, const char *row) {
    const char *action = page_after(row, ACTION_ROW);
    if (action != NULL && flow_begin(pages, of, action, item, NULL)) {
        sheet_go(sheet, ACTION_PAGE_NAME);
    }
}

#ifndef FOREBAY_PAGES_STANDING_H
#define FOREBAY_PAGES_STANDING_H

#include "pages/state.h"

/**
 * @file
 * How a service or a connector stands, in words that claim no more than its plugin said: a page says that a login is
 * there, never that it works.
 */

typedef struct standing {
    const char *text;
    sheet_role role;
} standing;

standing standing_of_item(sheet *sheet, const pages_clock *clock, const cJSON *item);

/** The same for a narrow column, where a limit takes at most 16 letters. */
standing standing_of_item_in_short(sheet *sheet, const pages_clock *clock, const cJSON *item);

/** What a listed item is called: its label, else its id. */
const char *standing_name(const cJSON *item);

standing standing_of_connector(sheet *sheet, const connector *each);

#endif

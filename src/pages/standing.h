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

/** The same for the page of the item alone, where a paused one has what its plugin says of it as well. */
standing standing_of_item_in_full(sheet *sheet, const pages_clock *clock, const cJSON *item);

/** The same for a narrow column, where a limit takes at most 16 letters. */
standing standing_of_item_in_short(sheet *sheet, const pages_clock *clock, const cJSON *item);

/** Whether standing_of_item is what the plugin itself `said`, and not words of this page. */
int standing_is_in_own_words(const cJSON *item);

/** Whether a key or a sign-in is there, both texts NULL when the plugin does not say it in a word this page knows. */
typedef struct credential_words {
    /** For a column. */
    const char *in_short;
    const char *in_full;
    sheet_role role;
} credential_words;

/** @implNote The plugin's own word is never shown, so one that puts the key there by mistake does not show it. */
credential_words credential_of_item(const cJSON *item);

/** What a listed item is called: its label, else its id. */
const char *standing_name(const cJSON *item);

standing standing_of_connector(sheet *sheet, const connector *each);

#endif

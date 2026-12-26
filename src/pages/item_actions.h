#ifndef FOREBAY_PAGES_ITEM_ACTIONS_H
#define FOREBAY_PAGES_ITEM_ACTIONS_H

#include "pages/sheet.h"
#include "pages/state.h"

/** @file What can be done with a listed item, as rows of the page that shows it or one of its accounts. */

/** The actions offered as the item stands, those that destroy something or the others; how many there are. */
size_t item_actions_tell(sheet *sheet, const connector *of, const cJSON *item, int destroying);

/** Begins the action such a row stands for on the item and opens its page; nothing for another row. */
void item_actions_follow(pages_state *pages, sheet *sheet, const connector *of, const cJSON *item, const char *row);

#endif

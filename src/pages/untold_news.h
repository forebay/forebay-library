#ifndef FOREBAY_PAGES_UNTOLD_NEWS_H
#define FOREBAY_PAGES_UNTOLD_NEWS_H

#include "cJSON.h"
#include "pages/sheet.h"

/** @file One thing that came of a run no page showed, and the list of them in the order they came. */

typedef struct untold_news {
    struct untold_news *next;
    char *text;
    sheet_role role;
    /** Whose run it was, NULL for what earlier pages kept. */
    char *plugin;
    /** Its entry for the file of pages/untold_file.h, NULL when memory ran out over it. */
    cJSON *run;
    /** Whether closing the pages keeps it while no page has said it. */
    int is_to_keep;
    /** The entries that stand in the file already, NULL for none. */
    cJSON *kept;
    /** Whether a page has said it. */
    int is_told;
} untold_news;

/** Takes `text` over, NULL as memory running out leaves it; `plugin` is copied. NULL when memory ran out. */
untold_news *untold_news_new(char *text, sheet_role role, const char *plugin);

void untold_news_free(untold_news *news);

/** Puts the news, taken over, last, in place of an equal line of the same plugin. */
void untold_news_add(untold_news **first, untold_news *news);

/** Drops the news that a page has said. */
void untold_news_drop_told(untold_news **first);

#endif

#ifndef FOREBAY_PAGES_PAGE_H
#define FOREBAY_PAGES_PAGE_H

#include "pages/standing.h"
#include "pages/state.h"

/**
 * @file
 * One kind of page. `rest` is what follows the kind in the page's name, such as the plugin and the item. Each member is
 * called with `mutex` held and writes what is to be told, or where to go, to the sheet; one a kind has no use for is NULL.
 */
typedef struct page_kind {
    /** The page's name, or its beginning where that ends in a slash. */
    const char *name;
    void (*tell)(pages_state *pages, sheet *sheet, const char *rest);
    void (*chosen)(pages_state *pages, sheet *sheet, const char *rest, const char *row);
    void (*filled)(pages_state *pages, const char *field, const char *value);
    /** `mutex` not held. */
    void (*left)(pages_state *pages);
} page_kind;

extern const page_kind PROVIDERS_PAGE;
extern const page_kind PROVIDER_PAGE;
extern const page_kind ADD_PAGE;
extern const page_kind ACCOUNTS_PAGE;
extern const page_kind PICK_MODEL_PAGE;
/** The action the user is in, whichever page it began on. */
extern const page_kind ACTION_PAGE;

#define ACTION_PAGE_NAME "action"
#define ADD_PAGE_NAME "add"
#define ACCOUNTS_PAGE_NAME "accounts"

/** A connector and what follows it in `<plugin>/<rest>`; the connector is NULL when none of that id is on. */
typedef struct page_place {
    connector *connector;
    const char *rest;
} page_place;

page_place page_place_of(pages_state *pages, const char *text);

/** What follows `beginning` in `text`, NULL when it does not begin with it. */
const char *page_after(const char *text, const char *beginning);

/** Says what keeps the list of connectors from being whole: that it is being read, or why it could not be. */
void page_tell_reading(const pages_state *pages, sheet *sheet);

/** Says of each connector that did not answer why its part is missing, so that a short list is not taken for the whole one. */
void page_tell_missing(const pages_state *pages, sheet *sheet);

/** How a connector stands, as a paragraph that names it. */
void page_tell_connector(sheet *sheet, const connector *each);

/** The row of a listed item, chosen as `item/<plugin>/<item>`. */
sheet_part *page_item_row(sheet *sheet, const connector *of, const cJSON *item, const char *indent);

/** Says in full beneath the page how the row stands, above what is said of it there already. */
void page_row_says(sheet *sheet, sheet_part *row, standing stands);

/** The cell that says how a row stands, in a column that never goes; beneath the page as well where it may be cut. */
void page_row_stands(sheet *sheet, sheet_part *row, standing stands);

/** The same for the row of a listed item, a limit in short words in the cell. */
void page_item_stands(const pages_state *pages, sheet *sheet, sheet_part *row, const cJSON *item);

/** Says beneath the page whether a key is there, unless how the item stands says it already. */
void page_item_says_credential(const pages_state *pages, sheet *sheet, sheet_part *row, const cJSON *item);

/** The same as a cell, empty when the plugin does not say. */
void page_item_credential(sheet *sheet, sheet_part *row, const cJSON *item);

/** Whether how the item stands leaves unsaid what its plugin says of its key. */
int page_leaves_credential_unsaid(const pages_state *pages, sheet *sheet, const cJSON *item);

/** Follows such a row; 0 when the row is none. */
int page_follow_item(sheet *sheet, const char *row);

#endif

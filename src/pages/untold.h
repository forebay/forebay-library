#ifndef FOREBAY_PAGES_UNTOLD_H
#define FOREBAY_PAGES_UNTOLD_H

#include "pages/flow.h"
#include "pages/job.h"
#include "pages/sheet.h"

/**
 * @file
 * What came of a run that no page was drawn with, since its page was left or closed, said beneath the page seen next,
 * whatever page that is. When the pages
 * are closed before, it is kept as `<state>/forebay/untold/<host id>.json` for the pages opened next. It holds what the page
 * would have said, so no secret.
 *
 * All of it is called with `mutex` held, but for untold_take and untold_keep.
 */

/** Adds what the run of `flow`, which nobody waits for any more, came to. */
void untold_add(pages_state *pages, const pages_flow *flow, const job_outcome *outcome);

/** Notes what the run of `flow` came to, which its page is about to show, until a page was drawn. */
void untold_await_drawing(pages_state *pages, const pages_flow *flow, const job_outcome *outcome);

/** Adds what was noted and not drawn, since what would show it goes. */
void untold_add_undrawn(pages_state *pages);

/** Whether the page told with the sheet stays to be seen, so that what it says is told. */
void untold_note_drawn(pages_state *pages, const sheet *sheet);

/** Says it beneath the page, behind `notice`, NULL for none; whether there was anything. */
int untold_tell(pages_state *pages, sheet *sheet, const char *notice, sheet_role role);

/** Drops what a page has said. */
void untold_drop_told(pages_state *pages);

/** Takes in what earlier pages kept under `state`, once for these pages. */
void untold_take(pages_state *pages, const char *state);

/** Keeps what no page said, once no job runs any more; lost when it cannot be written. */
void untold_keep(pages_state *pages);

void untold_free(pages_state *pages);

#endif

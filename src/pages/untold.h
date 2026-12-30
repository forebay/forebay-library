#ifndef FOREBAY_PAGES_UNTOLD_H
#define FOREBAY_PAGES_UNTOLD_H

#include "pages/flow.h"
#include "pages/job.h"
#include "pages/sheet.h"

/**
 * @file
 * What came of a run that no page was drawn with, since its page was left or closed, said beneath the page seen next,
 * whatever page that is. When the pages are closed before, only how it ended is kept for the pages opened next
 * (pages/untold_file.h): what its plugin or `run_action` said is never written to disk, whether or not a secret was typed.
 *
 * All of it is called with `mutex` held, but for untold_take, untold_let_go and untold_keep.
 */

/** Adds what the run of `flow`, which nobody waits for any more, came to. */
void untold_add(pages_state *pages, const pages_flow *flow, const job_outcome *outcome);

/**
 * Adds what a listing that answered says beside its items, when its last answer said something else: that something it started
 * may still run stands behind the plugin's own words there, and nothing in the answer tells the two apart. One that failed says
 * it on the plugin's row, one that was stopped is no news, and none is kept when the pages are closed.
 */
void untold_add_listing(pages_state *pages, connector *asked, const job_outcome *outcome);

/** Notes what the run of `flow` came to, which its page is about to show, until a page was drawn. */
void untold_await_drawing(pages_state *pages, const pages_flow *flow, const job_outcome *outcome);

/** Adds what was noted and not drawn, since what would show it goes. */
void untold_add_undrawn(pages_state *pages);

/** Whether the page told with the sheet stays to be seen, so that what it says is told. */
void untold_note_drawn(pages_state *pages, const sheet *sheet);

/** Says it beneath the page, behind `notice`, NULL for none; whether there was anything. */
int untold_tell(pages_state *pages, sheet *sheet, const char *notice, sheet_role role);

/** Drops what a page has said, which only a key of the user does. */
void untold_drop_told(pages_state *pages);

/** Takes in how the runs of earlier pages ended, once for these pages, named as `read` names them. The file keeps them. */
void untold_take(pages_state *pages, const known *read);

/**
 * Takes out of the file what a page drawn before this call has said. A program that dies earlier, and a file that cannot be
 * written, leave it there, and it is told again: better twice than never.
 */
void untold_let_go(pages_state *pages);

/** Keeps how the runs ended that no page said, once no job runs any more; lost when it cannot be written. */
void untold_keep(pages_state *pages);

void untold_free(pages_state *pages);

#endif

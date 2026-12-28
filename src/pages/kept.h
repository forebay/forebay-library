#ifndef FOREBAY_PAGES_KEPT_H
#define FOREBAY_PAGES_KEPT_H

#include "pages/job.h"
#include "pages/sheet.h"

/** @file What runs left behind in their plugins' settings, said beneath the page seen next, whatever page that is. */

/** Keeps what the job's run could not take back, every secret of its input left out. `mutex` not held. */
void kept_note(pages_job *job, const char *kept);

/** Says beneath the page what is kept, behind `notice`, NULL for none; whether there was anything. `mutex` held. */
int kept_tell(pages_state *pages, sheet *sheet, const char *notice);

/** Drops what a page has said. `mutex` held. */
void kept_drop_told(pages_state *pages);

void kept_free(pages_state *pages);

#endif

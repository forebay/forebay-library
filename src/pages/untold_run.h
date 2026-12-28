#ifndef FOREBAY_PAGES_UNTOLD_RUN_H
#define FOREBAY_PAGES_UNTOLD_RUN_H

#include "pages/job.h"
#include "pages/sheet.h"

/** @file How a run ended as these pages know it themselves, without a word of its plugin: an entry of pages/untold_file.h. */

/** What an answer or the question in it says, NULL for nothing. */
const char *untold_said_in(const cJSON *answer);

/** The words where no run can be named. */
#define UNTOLD_UNNAMED "Memory ran out over what an action came to. Look at what its plugin shows before you run it again."

/** NULL when memory runs out. */
cJSON *untold_run_of(const pages_state *pages, const char *plugin, const char *action, const job_outcome *outcome);

/** An entry for runs that cannot be named; NULL when memory runs out. */
cJSON *untold_run_unnamed(const pages_state *pages);

/**
 * What a page says of the entries, by the names `read` has for their plugins and actions, freed by the caller; NULL when
 * memory runs out. There is at least one.
 */
char *untold_runs_said(const cJSON *runs, const known *read, const pages_clock *clock, sheet_role *role);

#endif

#ifndef FOREBAY_PAGES_JOBS_H
#define FOREBAY_PAGES_JOBS_H

#include "pages/state.h"

/**
 * @file
 * The slow work, each piece on a thread of its own: reading which connectors are on, asking one what it has, and
 * running an action. A job that ends has the page told anew.
 */

/** Reads which connectors are on and then asks each of them; nothing while that runs. `mutex` held. */
void jobs_read(pages_state *pages);

/** Asks one connector anew, or once more after the job that still asks it ended; `mutex` held. */
void jobs_ask(pages_state *pages, connector *asked);

/** Asks what the flow's run would change of what its plugin may reach; 0 when that cannot start. `mutex` held. */
int jobs_ask_reach(pages_state *pages);

/** Runs the flow's action with what was given for it; 0 when that cannot start. `mutex` held. */
int jobs_run(pages_state *pages);

/** Stops the asking of every connector that is late; it is asked anew once that ended. `mutex` not held. */
void jobs_stop_late(pages_state *pages);

/** The page of the flow was left: frees the flow, once what it runs is stopped and has ended. `mutex` not held. */
void jobs_leave_flow(pages_state *pages);

/** Gives back what the jobs that are done held; `mutex` not held. */
void jobs_collect(pages_state *pages);

/** Stops every job and waits until none runs; none starts afterwards. `mutex` not held. */
void jobs_end(pages_state *pages);

#endif

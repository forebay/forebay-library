#ifndef FOREBAY_PAGES_STATE_H
#define FOREBAY_PAGES_STATE_H

#include <stddef.h>

#include "cJSON.h"
#include "pages/clock.h"
#include "pages/sheet.h"
#include "pages/thread.h"
#include "runtime/places.h"
#include "runtime/processes.h"
#include "runtime/ui.h"
#include "spisor/mutex.h"

/**
 * @file
 * What the pages know: the connectors that are on, what each said of its services, and the one action the user is in.
 * Everything from `mutex` on is read and changed under it, and no other library is called while it is held.
 */

typedef enum listing_state { LISTING_NONE, LISTING_ANSWERED, LISTING_FAILED } listing_state;

/** A connector that is on. What it listed stays while it is asked again, and when it then fails. */
typedef struct connector {
    char *id;
    cJSON *manifest;
    listing_state state;
    /** The job that asks it, NULL for none. */
    struct pages_job *asking;
    /** Whether something changed since it was asked, so that it is asked once more when that job ended. */
    int is_stale;
    cJSON *listing;
    /** Why it did not answer, NULL when memory ran out over it. */
    char *failure;
} connector;

typedef struct known {
    connector *connectors;
    size_t count;
    /** The connectors that are not on, records of `ui.session`'s groups `detected` and `available`. */
    cJSON *offered;
    /** How many plugins are on and cannot run. Which of them reach services is not known. */
    size_t problem_count;
    char *cache;
    char *state;
} known;

struct pages_flow;
struct pages_job;

typedef struct pages_state {
    const runtime_ui_definition *ui;
    const runtime_processes_definition *processes;
    const runtime_places_definition *places;
    pages_clock clock;
    pages_threads threads;
    char *plugin_pages;
    char *host_id;
    runtime_variable *environment;
    size_t environment_count;
    /** Has the page seen told anew, from any thread. */
    void (*changed)(void *context);
    void *changed_context;
    /** Tells the program that other models are on offer, from any thread; NULL for one that does not ask. */
    spisor_status (*offers_changed)(void *context);
    void *offers_context;

    spisor_mutex mutex;
    known known;
    int is_read;
    int is_reading;
    /** Whether the last reading of the plugins failed, and why, NULL when memory ran out over it. */
    int has_failed;
    char *read_failure;
    struct pages_flow *flow;
    struct pages_job *jobs;
    int is_ending;
    unsigned rounds;
    /** What was done last, said beneath the page seen next; NULL for nothing. */
    char *notice;
    sheet_role notice_role;
    /** What came of runs nobody waited for any more (pages/untold.h), NULL for nothing, which no notice replaces. */
    char *untold;
    sheet_role untold_role;
    /** Whether there is more of it that memory did not reach to say. */
    int has_unnamed_untold;
    /** Whether a page has said it. */
    int is_untold_told;
    /** What the run waited for last came to, as long as no page was drawn with it; NULL beside a set flag when memory ran out. */
    char *undrawn;
    sheet_role undrawn_role;
    int has_undrawn;
    /** How the runs in `untold` ended, for the file of pages/untold_file.h, and whether one could not be written down. */
    cJSON *untold_runs;
    int has_unnamed_run;
    /** The same of the run in `undrawn`, NULL when memory ran out. */
    cJSON *undrawn_run;
    /** Whether what earlier pages kept was taken in; only the reading of the plugins asks. */
    int is_untold_taken;
    /** The entries of the file that were taken in and still stand in it, NULL for none, and whether a page has said them. */
    cJSON *untold_kept;
    int is_kept_told;
    /** Whether memory ran out over what the user last did, which is then said in place of a notice. */
    int is_short;
    /** Whether the user went to the plugins' own pages, where a connector is switched on, off or installed. */
    int went_to_plugins;
    /** The question whose page is open, NULL for none, and whether the program was told its answer. */
    char *question;
    int is_answered;
} pages_state;

connector *state_connector(pages_state *pages, const char *id);

/** Has `text` said beneath the page, taking it over; NULL says that memory ran out. */
void state_notice(pages_state *pages, char *text, sheet_role role);
void state_clear_notice(pages_state *pages);

void known_free(known *known);

/** The parts, ended by NULL, one behind the other, freed by the caller; NULL when memory runs out. */
char *state_joined(const char *first, ...);

#endif

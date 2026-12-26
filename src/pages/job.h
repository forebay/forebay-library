#ifndef FOREBAY_PAGES_JOB_H
#define FOREBAY_PAGES_JOB_H

#include "pages/state.h"

/** @file One piece of slow work and what it is done with. `mutex` guards `cancel`, `is_stopped` and `is_done`. */

typedef struct pages_job {
    struct pages_job *next;
    pages_state *pages;
    void (*work)(struct pages_job *job);
    void *thread;
    runtime_processes_cancel *cancel;
    int is_stopped;
    int is_done;
    unsigned round;
    char *cache;
    char *state;
    char *plugin;
    char *action;
    /** A JSON object's text, secrets among it; NULL once the job has run. */
    char *input;
    char *approved;
} pages_job;

/** What an action's run came to: `answer`, NULL for none, or `failure`, NULL when memory ran out. */
typedef struct job_outcome {
    int is_answered;
    int is_stopped;
    cJSON *answer;
    char *failure;
} job_outcome;

/** NULL when memory runs out; `mutex` held. */
pages_job *job_new(pages_state *pages, void (*work)(pages_job *job));

/** A job that runs `action` with `input`; NULL when memory runs out, and for an input that is NULL. `mutex` held. */
pages_job *job_of_action(pages_state *pages, void (*work)(pages_job *job), const char *plugin, const cJSON *action,
                         const cJSON *input);

/** Overwrites the job's input and frees it, once it has run. */
void job_wipe_input(pages_job *job);

/** Frees a job that does not run, its input overwritten. */
void job_free(pages_job *job);

runtime_processes_run_action_argument job_argument(const pages_job *job);

/** Runs the job's action until it ended or was stopped; `mutex` not held. */
job_outcome job_run(pages_job *job);

void job_outcome_free(job_outcome *outcome);

#endif

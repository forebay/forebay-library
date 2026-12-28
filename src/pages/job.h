#ifndef FOREBAY_PAGES_JOB_H
#define FOREBAY_PAGES_JOB_H

#include "pages/state.h"

/** @file One piece of slow work and what it is done with. `mutex` guards `cancel` and the flags. */

typedef struct pages_job {
    struct pages_job *next;
    pages_state *pages;
    void (*work)(struct pages_job *job);
    void *thread;
    runtime_processes_cancel *cancel;
    int is_stopped;
    int is_done;
    /** Whether what the job came to was taken, so that another of its kind may start. */
    int has_ended;
    /** Whether the job runs for longer than an answer may take. */
    int is_late;
    /** What sets `is_late`, NULL for a job that has none. */
    void *alarm;
    /** Whether the job found other models on offer, so that the program is told once `mutex` is given back. */
    int brings_offers;
    unsigned round;
    char *cache;
    char *state;
    char *plugin;
    char *action;
    /** A JSON object's text, secrets among it; NULL once the job has run. */
    char *input;
    char *approved;
    /** The flow it runs for once its page was left, whose secrets are looked for in what it comes to; NULL before. */
    struct pages_flow *left;
} pages_job;

/** What an action's run came to: `answer`, NULL for none, or `failure`, NULL when memory ran out. */
typedef struct job_outcome {
    int is_answered;
    int is_stopped;
    /** Whether it ran, so that a stopped one without a `failure` lost it. */
    int is_run;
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

#include "pages/jobs.h"

#include <string.h>

#include "definition_support.h"
#include "model_id.h"
#include "pages/declared.h"
#include "pages/flow.h"
#include "pages/job.h"
#include "pages/offering.h"
#include "pages/reading.h"
#include "pages/untold.h"
#include "spisor/allocation.h"

#define LATE_MILLISECONDS 10000

static void forget_left(pages_job *job) {
    spisor_mutex_lock(&job->pages->mutex);
    pages_flow *left = job->left;
    job->left = NULL;
    spisor_mutex_unlock(&job->pages->mutex);
    flow_free(left);
}

/** @implNote Done only once `changed` returned, so a job is never joined, on the pages' thread, while it waits for them. */
static void work_and_tell(void *argument) {
    pages_job *job = argument;
    pages_state *pages = job->pages;
    job->work(job);
    job_wipe_input(job);
    forget_left(job);
    pages->changed(pages->changed_context);
    if (job->brings_offers && pages->offers_changed != NULL) {
        pages->offers_changed(pages->offers_context);
    }
    spisor_mutex_lock(&pages->mutex);
    job->is_done = 1;
    spisor_mutex_unlock(&pages->mutex);
}

/** Starts the job, taking it over; 0 when it cannot, the job then freed. NULL counts as one that cannot. */
static int start(pages_job *job) {
    if (job == NULL) {
        return 0;
    }
    pages_state *pages = job->pages;
    if (pages->is_ending || !pages->threads.start(&job->thread, work_and_tell, job)) {
        job_free(job);
        return 0;
    }
    job->next = pages->jobs;
    pages->jobs = job;
    return 1;
}

static const char *fault_of_listing(const cJSON *listing) {
    const char *provider = declared_text(listing, "provider");
    if (!cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(listing, "items"))) {
        return "its answer lists nothing this page can read";
    }
    return provider == NULL || model_id_is_provider_name(provider)
               ? NULL
               : "its models go by a name with : or / in it, which no model's id can hold";
}

/** Takes what the connector listed, or why it did not; whether it offers other models than before. */
static int take_listing(connector *asked, job_outcome *outcome) {
    const char *fault = fault_of_listing(outcome->answer);
    spisor_memory_release(asked->failure);
    asked->failure = NULL;
    if (fault == NULL) {
        int is_new = offering_is_new(asked->listing, outcome->answer);
        cJSON_Delete(asked->listing);
        asked->listing = outcome->answer;
        outcome->answer = NULL;
        asked->state = LISTING_ANSWERED;
        return is_new;
    }
    asked->state = LISTING_FAILED;
    asked->failure = outcome->is_answered ? spisor_memory_duplicate_text(fault) : outcome->failure;
    if (!outcome->is_answered) {
        outcome->failure = NULL;
    }
    return 0;
}

static void work_on_listing(pages_job *job) {
    pages_state *pages = job->pages;
    job_outcome outcome = job_run(job);
    spisor_mutex_lock(&pages->mutex);
    connector *asked = state_connector(pages, job->plugin);
    job->has_ended = 1;
    untold_add_listing(pages, job, asked == NULL ? job->plugin : declared_name(asked->manifest), &outcome);
    if (asked != NULL && asked->asking == job) {
        asked->asking = NULL;
        if (!outcome.is_stopped) {
            job->brings_offers = take_listing(asked, &outcome);
        }
        if (asked->is_stale) {
            jobs_ask(pages, asked);
        }
    }
    spisor_mutex_unlock(&pages->mutex);
    job_outcome_free(&outcome);
}

static void say_late(void *argument) {
    pages_job *job = argument;
    pages_state *pages = job->pages;
    spisor_mutex_lock(&pages->mutex);
    job->is_late = 1;
    spisor_mutex_unlock(&pages->mutex);
    pages->changed(pages->changed_context);
}

/** The job that asks the connector, also one from before it was switched off for a while; NULL for none. */
static pages_job *asking_of(const pages_state *pages, const char *id) {
    pages_job *job = pages->jobs;
    while (job != NULL && (job->work != work_on_listing || job->has_ended || strcmp(job->plugin, id) != 0)) {
        job = job->next;
    }
    return job;
}

/** @implNote Without an alarm the job counts as late at once, or asking again could never stop it. */
static void watch(pages_job *job) {
    job->is_late = !job->pages->threads.start_after(&job->alarm, LATE_MILLISECONDS, say_late, job);
}

void jobs_ask(pages_state *pages, connector *asked) {
    const cJSON *listing = declared_listing(asked->manifest);
    if (listing == NULL) {
        return;
    }
    asked->asking = asking_of(pages, asked->id);
    asked->is_stale = asked->asking != NULL;
    if (asked->is_stale) {
        return;
    }
    cJSON *nothing = cJSON_CreateObject();
    pages_job *job = job_of_action(pages, work_on_listing, asked->id, listing, nothing);
    cJSON_Delete(nothing);
    if (start(job)) {
        asked->asking = job;
        watch(job);
        return;
    }
    spisor_memory_release(asked->failure);
    asked->failure = NULL;
    asked->state = LISTING_FAILED;
}

/** Whether other connectors are on than before. */
static int take_known(pages_state *pages, known *read) {
    known before = pages->known;
    int is_new = offering_has_other_connectors(&before, read);
    reading_keep_listings(&before, read);
    pages->known = *read;
    memset(read, 0, sizeof *read);
    known_free(&before);
    return is_new;
}

/** What was known stays when the plugins could not be read, and is asked again all the same. Answers as take_known. */
static int take_reading(pages_state *pages, known *read, char *failure, int is_read) {
    spisor_memory_release(pages->read_failure);
    pages->read_failure = failure;
    pages->has_failed = !is_read;
    pages->is_reading = 0;
    pages->is_read = 1;
    int is_new = is_read && take_known(pages, read);
    for (size_t index = 0; index < pages->known.count; index++) {
        jobs_ask(pages, &pages->known.connectors[index]);
    }
    return is_new;
}

static void work_on_reading(pages_job *job) {
    pages_state *pages = job->pages;
    known read = {0};
    char *failure = NULL;
    int is_read = reading_of(pages, &read, &failure);
    if (is_read) {
        untold_take(pages, &read);
    }
    spisor_mutex_lock(&pages->mutex);
    job->brings_offers = take_reading(pages, &read, failure, is_read);
    spisor_mutex_unlock(&pages->mutex);
}

void jobs_read(pages_state *pages) {
    if (pages->is_reading) {
        return;
    }
    pages->is_reading = start(job_new(pages, work_on_reading));
    if (!pages->is_reading) {
        take_reading(pages, NULL, NULL, 0);
    }
}

static int is_waited_for(const pages_job *job) {
    return job->pages->flow != NULL && job->pages->flow->round == job->round;
}

static void work_on_run(pages_job *job) {
    pages_state *pages = job->pages;
    job_outcome outcome = job_run(job);
    spisor_mutex_lock(&pages->mutex);
    connector *changed = state_connector(pages, job->plugin);
    if (changed != NULL && !pages->is_ending) {
        jobs_ask(pages, changed);
    }
    if (job->left != NULL || pages->is_ending) {
        untold_add(pages, job->left != NULL ? job->left : pages->flow, &outcome);
    } else {
        untold_await_drawing(pages, pages->flow, &outcome);
        if (outcome.is_answered) {
            flow_answered(pages, outcome.answer);
        } else {
            flow_failed(pages, outcome.failure);
        }
    }
    spisor_mutex_unlock(&pages->mutex);
    job_outcome_free(&outcome);
}

static void work_on_reach(pages_job *job) {
    pages_state *pages = job->pages;
    const runtime_processes_definition *processes = pages->processes;
    const runtime_processes_run_action_argument argument = job_argument(job);
    runtime_processes_reach_answer answer = SPISOR_INIT(runtime_processes_reach_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = processes->action_reach(processes->context, &argument, &answer, &refusal);
    char *reach = status == SPISOR_OK && answer.reach != NULL ? spisor_memory_duplicate_text(answer.reach) : NULL;
    char *failure = status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY ? NULL : reading_refusal(&refusal);
    int is_known = status == SPISOR_OK && (answer.reach == NULL || reach != NULL);
    int adds = answer.adds != 0;
    processes->release_reach_answer(processes->context, &answer);
    processes->release_refusal(processes->context, &refusal);
    spisor_mutex_lock(&pages->mutex);
    if (is_waited_for(job) && is_known) {
        flow_reaches(pages, reach, adds);
        reach = NULL;
    } else if (is_waited_for(job)) {
        flow_failed(pages, failure);
    }
    spisor_mutex_unlock(&pages->mutex);
    spisor_memory_release(reach);
    spisor_memory_release(failure);
}

static int start_for_flow(pages_state *pages, void (*work)(pages_job *job)) {
    pages_flow *flow = pages->flow;
    cJSON *input = flow_input(flow);
    pages_job *job = job_of_action(pages, work, flow->plugin, flow->action, input);
    forebay_delete_overwritten(input);
    if (job != NULL && flow->approved != NULL) {
        job->approved = spisor_memory_duplicate_text(flow->approved);
        if (job->approved == NULL) {
            job_free(job);
            return 0;
        }
    }
    flow->round = job == NULL ? 0 : job->round;
    return start(job);
}

int jobs_ask_reach(pages_state *pages) {
    return start_for_flow(pages, work_on_reach);
}

int jobs_run(pages_state *pages) {
    return start_for_flow(pages, work_on_run);
}

static void request_stop(pages_job *job) {
    pages_state *pages = job->pages;
    spisor_mutex_lock(&pages->mutex);
    job->is_stopped = 1;
    runtime_processes_cancel *cancel = job->cancel;
    spisor_mutex_unlock(&pages->mutex);
    if (cancel != NULL) {
        pages->processes->request_cancel(pages->processes->context, cancel, NULL);
    }
}

static pages_job *late_job(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    pages_job *job = pages->jobs;
    while (job != NULL && (!job->is_late || job->is_stopped || job->has_ended)) {
        job = job->next;
    }
    spisor_mutex_unlock(&pages->mutex);
    return job;
}

void jobs_stop_late(pages_state *pages) {
    for (pages_job *job = late_job(pages); job != NULL; job = late_job(pages)) {
        request_stop(job);
    }
}

static pages_job *job_of_round(pages_state *pages, unsigned round) {
    pages_job *job = pages->jobs;
    while (job != NULL && job->round != round) {
        job = job->next;
    }
    return job;
}

void jobs_leave_flow(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    pages_flow *flow = pages->flow;
    pages_job *job = flow != NULL && flow->phase == FLOW_RUNNING ? job_of_round(pages, flow->round) : NULL;
    pages->flow = NULL;
    if (flow != NULL && flow->phase != FLOW_OVER) {
        untold_add_undrawn(pages);
    }
    if (job != NULL) {
        job->left = flow;
        flow = NULL;
    }
    spisor_mutex_unlock(&pages->mutex);
    flow_free(flow);
    if (job != NULL) {
        request_stop(job);
    }
}

/** Takes the first job off the list, or the first that is done; NULL when there is none. */
static pages_job *take_job(pages_state *pages, int only_done) {
    spisor_mutex_lock(&pages->mutex);
    pages_job **at = &pages->jobs;
    while (*at != NULL && only_done && !(*at)->is_done) {
        at = &(*at)->next;
    }
    pages_job *job = *at;
    if (job != NULL) {
        *at = job->next;
    }
    spisor_mutex_unlock(&pages->mutex);
    return job;
}

static void join_jobs(pages_state *pages, int only_done) {
    for (pages_job *job = take_job(pages, only_done); job != NULL; job = take_job(pages, only_done)) {
        pages->threads.join(job->thread);
        job_free(job);
    }
}

void jobs_collect(pages_state *pages) {
    join_jobs(pages, 1);
}

void jobs_end(pages_state *pages) {
    spisor_mutex_lock(&pages->mutex);
    pages->is_ending = 1;
    pages_job *first = pages->jobs;
    spisor_mutex_unlock(&pages->mutex);
    for (pages_job *job = first; job != NULL; job = job->next) {
        request_stop(job);
    }
    join_jobs(pages, 0);
}

#include "pages/job.h"

#include <string.h>

#include "definition_support.h"
#include "pages/kept.h"
#include "pages/reading.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_value.h"

#define FIRST_INPUT_BYTES 1024
#define LARGEST_INPUT_BYTES (16 * 1024 * 1024)

void job_wipe_input(pages_job *job) {
    if (job->input != NULL) {
        spisor_overwrite(job->input, strlen(job->input));
        spisor_memory_release(job->input);
        job->input = NULL;
    }
}

void job_free(pages_job *job) {
    if (job->alarm != NULL) {
        job->pages->threads.call_off(job->alarm);
    }
    if (job->cancel != NULL) {
        job->pages->processes->release_cancel(job->pages->processes->context, job->cancel);
    }
    job_wipe_input(job);
    spisor_memory_release(job->cache);
    spisor_memory_release(job->state);
    spisor_memory_release(job->plugin);
    spisor_memory_release(job->action);
    cJSON_Delete(job->declared);
    spisor_memory_release(job->approved);
    spisor_memory_release(job);
}

pages_job *job_new(pages_state *pages, void (*work)(pages_job *job)) {
    pages_job *job = spisor_memory_allocate_zeroed(1, sizeof *job);
    if (job != NULL) {
        job->pages = pages;
        job->work = work;
        job->round = ++pages->rounds;
    }
    return job;
}

/**
 * The tree's text, written into blocks that are each overwritten when they turn out too small.
 *
 * @implNote cJSON's own printing frees such a block as it is, a key still in it.
 */
static char *input_text(const cJSON *input) {
    for (size_t size = FIRST_INPUT_BYTES; size <= LARGEST_INPUT_BYTES; size *= 2) {
        char *text = spisor_memory_allocate_zeroed(1, size);
        if (text == NULL) {
            return NULL;
        }
        if (cJSON_PrintPreallocated((cJSON *)input, text, (int)size, 0)) {
            return text;
        }
        spisor_overwrite(text, size);
        spisor_memory_release(text);
    }
    return NULL;
}

pages_job *job_of_action(pages_state *pages, void (*work)(pages_job *job), const char *plugin, const cJSON *action,
                         const cJSON *input) {
    pages_job *job = job_new(pages, work);
    if (job == NULL || input == NULL) {
        spisor_memory_release(job);
        return NULL;
    }
    job->cache = spisor_memory_duplicate_text(pages->known.cache);
    job->state = spisor_memory_duplicate_text(pages->known.state);
    job->plugin = spisor_memory_duplicate_text(plugin);
    job->action = spisor_memory_duplicate_text(action->string);
    job->declared = cJSON_Duplicate(action, 1);
    job->input = input_text(input);
    if (job->cache == NULL || job->state == NULL || job->plugin == NULL || job->action == NULL || job->declared == NULL ||
        job->input == NULL) {
        job_free(job);
        return NULL;
    }
    return job;
}

runtime_processes_run_action_argument job_argument(const pages_job *job) {
    runtime_processes_run_action_argument argument = SPISOR_INIT(runtime_processes_run_action_argument);
    argument.cache = job->cache;
    argument.state = job->state;
    argument.environment = job->pages->environment;
    argument.environment_count = job->pages->environment_count;
    argument.loader_id = job->pages->host_id;
    argument.plugin = job->plugin;
    argument.action = job->action;
    argument.input = job->input;
    argument.approved_reach = job->approved;
    argument.cancel = job->cancel;
    return argument;
}

void job_outcome_free(job_outcome *outcome) {
    forebay_delete_overwritten(outcome->answer);
    if (outcome->failure != NULL) {
        spisor_overwrite(outcome->failure, strlen(outcome->failure));
    }
    spisor_memory_release(outcome->failure);
}

/** Opens the job's cancel, saying whether the job was stopped before; 0 when it was, or none could be opened. */
static int open_cancel(pages_job *job, int *is_stopped) {
    const runtime_processes_definition *processes = job->pages->processes;
    runtime_processes_cancel *cancel = NULL;
    int is_opened = processes->open_cancel(processes->context, &cancel, NULL) == SPISOR_OK;
    spisor_mutex_lock(&job->pages->mutex);
    job->cancel = cancel;
    *is_stopped = job->is_stopped;
    spisor_mutex_unlock(&job->pages->mutex);
    return is_opened && !*is_stopped;
}

static void take_run(job_outcome *outcome, const runtime_processes_run_action_answer *run) {
    outcome->is_stopped = run->cancelled != 0;
    if (run->failure != NULL) {
        outcome->failure = spisor_memory_duplicate_text(run->failure);
        return;
    }
    outcome->is_answered = run->result == NULL || run->result->kind == SPISOR_VALUE_NONE ||
                           spisor_json_of_value(run->result, &outcome->answer) == SPISOR_OK;
}

job_outcome job_run(pages_job *job) {
    const runtime_processes_definition *processes = job->pages->processes;
    runtime_processes_run_action_answer answer = SPISOR_INIT(runtime_processes_run_action_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    job_outcome outcome = {0};
    if (!open_cancel(job, &outcome.is_stopped)) {
        return outcome;
    }
    const runtime_processes_run_action_argument argument = job_argument(job);
    spisor_status status = processes->run_action(processes->context, &argument, &answer, &refusal);
    if (status == SPISOR_OK) {
        take_run(&outcome, &answer);
        if (answer.kept != NULL) {
            kept_note(job, answer.kept);
        }
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        outcome.failure = reading_refusal(&refusal);
    }
    processes->release_run_action_answer(processes->context, &answer);
    processes->release_refusal(processes->context, &refusal);
    return outcome;
}

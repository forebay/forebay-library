#ifndef FOREBAY_TEST_PAGES_SERVICES_H
#define FOREBAY_TEST_PAGES_SERVICES_H

/**
 * @file
 * `runtime`'s services as the pages are handed them, answering what a test wrote down, and threads that run when the test
 * says so and on its own thread. The plugins and their services are invented.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "naula/json.h"
#include "pages/open.h"
#include "spisor/file.h"
#include "spisor/json_value.h"
#include "spisor/value.h"
#include "support.h"

#define STAND_IN_WORK 32
#define NOON 1798027200000.0

typedef struct queued_work {
    void (*run)(void *argument);
    void *argument;
    int is_run;
} queued_work;

typedef struct stand_in_answer {
    const char *plugin;
    const char *action;
    /** The JSON the action answers, or NULL for a run that failed with `failure`. */
    const char *result;
    const char *failure;
} stand_in_answer;

typedef struct stand_in_services {
    const char *manifests[4];
    const char *detected;
    const char *available;
    const char *problems;
    const char *session_refusal;
    stand_in_answer answers[16];
    const char *reach;
    uint32_t adds_reach;
    char last_input[4096];
    char last_action[128];
    char last_approved[256];
    char last_environment[128];
    /** Called once inside the next run of an action with an input, NULL for none. */
    void (*meanwhile)(void);
    /** What a run says that is stopped while it runs, NULL for one that finishes all the same. */
    const char *stopped_as;
    /** Called once while the next listing runs, NULL for nothing. */
    void (*while_listing)(void);
    int run_count;
    int reach_count;
    int session_count;
    int cancel_count;
    int open_cancels;
    int chosen_count;
    int offers_changes;
    char chosen[256];
    spisor_status chooser_status;
} stand_in_services;

static stand_in_services services;
static queued_work work[STAND_IN_WORK];
static double now_told = NOON;
static char state_folder[1200];

static inline double stand_in_now(void) {
    return now_told;
}

static inline int stand_in_local(time_t moment, struct tm *shown) {
#if defined(_WIN32)
    return gmtime_s(shown, &moment) == 0;
#else
    return gmtime_r(&moment, shown) != NULL;
#endif
}

static inline int stand_in_start(void **thread, void (*run)(void *argument), void *argument) {
    for (int index = 0; index < STAND_IN_WORK; index++) {
        if (work[index].run == NULL) {
            work[index] = (queued_work){run, argument, 0};
            *thread = &work[index];
            return 1;
        }
    }
    return 0;
}

static inline void run_work(queued_work *queued) {
    if (queued->run != NULL && !queued->is_run) {
        queued->is_run = 1;
        queued->run(queued->argument);
    }
}

static queued_work alarms[STAND_IN_WORK];
/** Whether no alarm can be set. */
static int alarms_are_out;

static inline int stand_in_start_after(void **thread, unsigned milliseconds, void (*run)(void *argument), void *argument) {
    for (int index = 0; index < STAND_IN_WORK; index++) {
        if (!alarms_are_out && alarms[index].run == NULL && milliseconds == 10000) {
            alarms[index] = (queued_work){run, argument, 0};
            *thread = &alarms[index];
            return 1;
        }
    }
    return 0;
}

static inline void stand_in_call_off(void *thread) {
    memset(thread, 0, sizeof(queued_work));
}

/** So much time passes that every alarm still set goes off. */
static inline void let_time_pass(void) {
    for (int index = 0; index < STAND_IN_WORK; index++) {
        run_work(&alarms[index]);
    }
}

static inline void stand_in_join(void *thread) {
    run_work(thread);
    memset(thread, 0, sizeof(queued_work));
}

/** Runs what waits, and what that starts, until nothing is left. */
static inline void run_all_work(void) {
    for (int is_busy = 1; is_busy;) {
        is_busy = 0;
        for (int index = 0; index < STAND_IN_WORK; index++) {
            if (work[index].run != NULL && !work[index].is_run) {
                is_busy = 1;
                run_work(&work[index]);
            }
        }
    }
}

static inline int waiting_work(void) {
    int count = 0;
    for (int index = 0; index < STAND_IN_WORK; index++) {
        count += work[index].run != NULL && !work[index].is_run;
    }
    return count;
}

/** Runs the piece of work that has waited the longest. */
static inline void run_next_work(void) {
    for (int index = 0; index < STAND_IN_WORK; index++) {
        if (work[index].run != NULL && !work[index].is_run) {
            run_work(&work[index]);
            return;
        }
    }
}

typedef struct stand_in_storage {
    spisor_value_tree trees[8];
    runtime_ui_session_plugin plugins[4];
    int count;
} stand_in_storage;

static inline spisor_status value_of(const char *text, spisor_value_tree *tree) {
    cJSON *json = cJSON_Parse(text);
    spisor_status status = json == NULL ? SPISOR_OUT_OF_MEMORY : spisor_value_of_json(json, tree);
    cJSON_Delete(json);
    return status;
}

static inline const spisor_value *stored(stand_in_storage *storage, const char *text, spisor_status *status) {
    spisor_value_tree *tree = &storage->trees[storage->count++];
    tree->size = (uint32_t)sizeof *tree;
    if (*status == SPISOR_OK) {
        *status = value_of(text == NULL ? "[]" : text, tree);
    }
    return &tree->root;
}

static inline spisor_status stand_in_session(void *context, const runtime_ui_session_argument *argument,
                                      runtime_ui_session_answer *answer, spisor_refusal *refusal) {
    spisor_status status = SPISOR_OK;
    (void)context;
    (void)argument;
    services.session_count++;
    if (services.session_refusal != NULL) {
        return spisor_refuse(refusal, services.session_refusal, "look at it");
    }
    stand_in_storage *storage = calloc(1, sizeof *storage);
    if (storage == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->storage = storage;
    answer->plugins = storage->plugins;
    for (int index = 0; index < 4 && services.manifests[index] != NULL; index++) {
        const spisor_value *manifest = stored(storage, services.manifests[index], &status);
        const spisor_value *id = status == SPISOR_OK ? spisor_value_member(manifest, "id", 2) : NULL;
        storage->plugins[index].description = manifest;
        storage->plugins[index].id = id == NULL ? "" : id->text;
        answer->plugin_count++;
    }
    answer->detected = stored(storage, services.detected, &status);
    answer->available = stored(storage, services.available, &status);
    answer->problems = stored(storage, services.problems, &status);
    return status;
}

static inline void stand_in_release_session(void *context, runtime_ui_session_answer *answer) {
    stand_in_storage *storage = answer->storage;
    (void)context;
    for (int index = 0; storage != NULL && index < storage->count; index++) {
        spisor_value_release(&storage->trees[index]);
    }
    free(storage);
    answer->storage = NULL;
}

static inline void stand_in_release_refusal(void *context, spisor_refusal *refusal) {
    (void)context;
    spisor_refusal_release(refusal);
}

static inline spisor_status stand_in_resolve(void *context, const runtime_places_resolve_argument *argument,
                                      runtime_places_answer *answer, spisor_refusal *refusal) {
    (void)context;
    (void)argument;
    (void)refusal;
    answer->home = "/orchard";
    answer->state = state_folder;
    answer->cache = "/orchard/cache";
    return SPISOR_OK;
}

static inline void stand_in_release_places(void *context, runtime_places_answer *answer) {
    (void)context;
    (void)answer;
}

struct runtime_processes_cancel {
    int is_requested;
};

static inline spisor_status stand_in_open_cancel(void *context, runtime_processes_cancel **cancel, spisor_refusal *refusal) {
    (void)context;
    (void)refusal;
    *cancel = calloc(1, sizeof **cancel);
    services.open_cancels += *cancel != NULL;
    return *cancel == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static inline spisor_status stand_in_request_cancel(void *context, runtime_processes_cancel *cancel, spisor_refusal *refusal) {
    (void)context;
    (void)refusal;
    cancel->is_requested = 1;
    services.cancel_count++;
    return SPISOR_OK;
}

static inline void stand_in_release_cancel(void *context, runtime_processes_cancel *cancel) {
    (void)context;
    services.open_cancels--;
    free(cancel);
}

static inline const stand_in_answer *answer_for(const runtime_processes_run_action_argument *argument) {
    for (int index = 0; index < 16 && services.answers[index].plugin != NULL; index++) {
        const stand_in_answer *answer = &services.answers[index];
        if (strcmp(answer->plugin, argument->plugin) == 0 && strcmp(answer->action, argument->action) == 0) {
            return answer;
        }
    }
    return NULL;
}

static inline void note_run(const runtime_processes_run_action_argument *argument) {
    services.run_count++;
    if (strcmp(argument->input, "{}") != 0) {
        snprintf(services.last_input, sizeof services.last_input, "%s", argument->input);
        snprintf(services.last_action, sizeof services.last_action, "%s/%s", argument->plugin, argument->action);
        snprintf(services.last_approved, sizeof services.last_approved, "%s",
                 argument->approved_reach == NULL ? "" : argument->approved_reach);
    }
    snprintf(services.last_environment, sizeof services.last_environment, "%s=%s %s",
             argument->environment_count == 0 ? "" : argument->environment[0].name,
             argument->environment_count == 0 ? "" : argument->environment[0].value, argument->loader_id);
}

static inline spisor_status stand_in_run_action(void *context, const runtime_processes_run_action_argument *argument,
                                         runtime_processes_run_action_answer *answer, spisor_refusal *refusal) {
    (void)context;
    const stand_in_answer *given = answer_for(argument);
    note_run(argument);
    if (argument->cancel != NULL && argument->cancel->is_requested) {
        answer->cancelled = 1;
        answer->failure = "it was cancelled";
        return SPISOR_OK;
    }
    if (services.meanwhile != NULL && strcmp(argument->input, "{}") != 0) {
        void (*meanwhile)(void) = services.meanwhile;
        services.meanwhile = NULL;
        meanwhile();
    }
    if (services.while_listing != NULL && strcmp(argument->input, "{}") == 0) {
        void (*while_listing)(void) = services.while_listing;
        services.while_listing = NULL;
        while_listing();
    }
    if (services.stopped_as != NULL && argument->cancel != NULL && argument->cancel->is_requested) {
        answer->cancelled = 1;
        answer->failure = services.stopped_as;
        return SPISOR_OK;
    }
    if (given == NULL) {
        return spisor_refuse(refusal, "there is no such action", NULL);
    }
    if (given->result == NULL) {
        answer->failure = given->failure;
        answer->exit_code = 1;
        return SPISOR_OK;
    }
    spisor_value_tree *tree = calloc(1, sizeof *tree);
    if (tree == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    tree->size = (uint32_t)sizeof *tree;
    answer->storage = tree;
    answer->result = &tree->root;
    return value_of(given->result, tree);
}

static inline void stand_in_release_run(void *context, runtime_processes_run_action_answer *answer) {
    (void)context;
    if (answer->storage != NULL) {
        spisor_value_release(answer->storage);
        free(answer->storage);
        answer->storage = NULL;
    }
}

static inline spisor_status stand_in_action_reach(void *context, const runtime_processes_run_action_argument *argument,
                                           runtime_processes_reach_answer *answer, spisor_refusal *refusal) {
    (void)context;
    (void)argument;
    (void)refusal;
    services.reach_count++;
    answer->reach = services.reach;
    answer->adds = services.adds_reach;
    return SPISOR_OK;
}

static inline void stand_in_release_reach(void *context, runtime_processes_reach_answer *answer) {
    (void)context;
    (void)answer;
}

static inline spisor_status stand_in_offers_changed(void *context) {
    (void)context;
    services.offers_changes++;
    return SPISOR_OK;
}

static inline spisor_status stand_in_chosen(void *context, const forebay_pages_choice *choice) {
    (void)context;
    services.chosen_count++;
    snprintf(services.chosen, sizeof services.chosen, "%s %s, %s, %s %s", choice->question, choice->id, choice->name,
             choice->provider, choice->model);
    return services.chooser_status;
}

static const runtime_ui_definition UI = {.size = (uint32_t)sizeof(runtime_ui_definition), .session = stand_in_session,
                                         .release_session_answer = stand_in_release_session,
                                         .release_refusal = stand_in_release_refusal};
static const runtime_places_definition PLACES = {.size = (uint32_t)sizeof(runtime_places_definition),
                                                 .resolve = stand_in_resolve, .release_answer = stand_in_release_places,
                                                 .release_refusal = stand_in_release_refusal};
static const runtime_processes_definition PROCESSES = {
    .size = (uint32_t)sizeof(runtime_processes_definition), .run_action = stand_in_run_action,
    .release_run_action_answer = stand_in_release_run, .open_cancel = stand_in_open_cancel,
    .request_cancel = stand_in_request_cancel, .release_cancel = stand_in_release_cancel,
    .action_reach = stand_in_action_reach, .release_reach_answer = stand_in_release_reach,
    .release_refusal = stand_in_release_refusal};
static const forebay_pages_chooser CHOOSER = {(uint32_t)sizeof(forebay_pages_chooser), NULL, stand_in_chosen,
                                              stand_in_offers_changed};
static const pages_clock STAND_IN_CLOCK = {stand_in_now, stand_in_local};
static const pages_threads STAND_IN_THREADS = {stand_in_start, stand_in_join, stand_in_start_after, stand_in_call_off};
static const runtime_variable ENVIRONMENT[] = {{"ORCHARD", "north"}};

/** What the pages keep in `state_folder` when they are closed. */
static char kept_file[1500];
static char registration_file[1400];

static inline void write_text(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    if (file == NULL || fputs(text, file) < 0 || fclose(file) != 0) {
        support_fail(path, "cannot be written");
        exit(1);
    }
}

/** A state folder of this run of the tests, in which the loader is registered and earlier pages kept nothing. */
static inline void begin_state(void) {
    char folder[1400];
    snprintf(state_folder, sizeof state_folder, "%s/pages-%ld", LIBRARY_SCRATCH_PATH, (long)support_process_id());
    snprintf(folder, sizeof folder, "%s/hosts/orchard-loader/forebay", state_folder);
    snprintf(kept_file, sizeof kept_file, "%s/untold.json", folder);
    snprintf(registration_file, sizeof registration_file, "%s/hosts/orchard-loader.json", state_folder);
    spisor_make_directories(folder);
    remove(kept_file);
    write_text(registration_file, "{}");
}

static inline void services_begin(void) {
    begin_state();
    memset(&services, 0, sizeof services);
    memset(work, 0, sizeof work);
    memset(alarms, 0, sizeof alarms);
    now_told = NOON;
}

static inline forebay_pages_open_argument open_argument(const terminal_writer *writer) {
    forebay_pages_open_argument argument = SPISOR_INIT(forebay_pages_open_argument);
    argument.writer = writer;
    argument.prefix = "reach/";
    argument.environment = ENVIRONMENT;
    argument.environment_count = 1;
    argument.host_id = "orchard-loader";
    argument.plugin_pages = "own/";
    argument.chooser = &CHOOSER;
    argument.ui = &UI;
    argument.processes = &PROCESSES;
    argument.places = &PLACES;
    return argument;
}

static inline const forebay_pages_definition *pages_definition(void) {
    return forebay_pages_definition_of();
}

#endif

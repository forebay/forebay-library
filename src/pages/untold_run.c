#include "pages/untold_run.h"

#include <string.h>

#include "pages/declared.h"
#include "spisor/allocation.h"

#define NOT_SHOWN \
    "What was said then was not shown, so look whether something it started still runs, and if a setting was to be changed for it, " \
    "into the settings of its plugin."

typedef struct run_ending {
    const char *name;
    const char *said;
    sheet_role role;
} run_ending;

enum { ENDED_DONE, ENDED_ASKING, ENDED_STOPPED, ENDED_FAILED, ENDED_REFUSED, ENDED_UNKNOWN, ENDING_COUNT };

static const run_ending ENDINGS[ENDING_COUNT] = {
    [ENDED_DONE] = {"done", " was done", ROLE_WARNING},
    [ENDED_ASKING] = {"asking", " was left with a question", ROLE_WARNING},
    [ENDED_STOPPED] = {"stopped", " was stopped", ROLE_WARNING},
    [ENDED_FAILED] = {"failed", " failed", ROLE_DANGER},
    [ENDED_REFUSED] = {"refused", " was refused", ROLE_DANGER},
    [ENDED_UNKNOWN] = {"unknown", " ended when memory ran out, so look whether it was done", ROLE_DANGER},
};

static const run_ending *ending_of(const job_outcome *outcome) {
    int is_asking = cJSON_GetObjectItemCaseSensitive(outcome->answer, "ask") != NULL;
    return &ENDINGS[outcome->is_answered       ? (is_asking ? ENDED_ASKING : ENDED_DONE)
                    : outcome->is_stopped      ? ENDED_STOPPED
                    : outcome->failure == NULL ? ENDED_UNKNOWN
                    : outcome->is_run          ? ENDED_FAILED
                                               : ENDED_REFUSED];
}

static const run_ending *ending_named(const char *name) {
    for (int index = 0; name != NULL && index < ENDING_COUNT; index++) {
        if (strcmp(ENDINGS[index].name, name) == 0) {
            return &ENDINGS[index];
        }
    }
    return &ENDINGS[ENDED_UNKNOWN];
}

cJSON *untold_run_unnamed(const pages_state *pages) {
    cJSON *run = cJSON_CreateObject();
    if (cJSON_AddNumberToObject(run, "at", pages->clock.now()) == NULL) {
        cJSON_Delete(run);
        return NULL;
    }
    return run;
}

cJSON *untold_run_of(const pages_state *pages, const char *plugin, const char *action, const job_outcome *outcome) {
    cJSON *run = untold_run_unnamed(pages);
    if (cJSON_AddStringToObject(run, "plugin", plugin) == NULL ||
        cJSON_AddStringToObject(run, "action", action) == NULL ||
        cJSON_AddStringToObject(run, "ended", ending_of(outcome)->name) == NULL) {
        cJSON_Delete(run);
        return NULL;
    }
    return run;
}

static const cJSON *manifest_of(const known *read, const char *plugin) {
    for (size_t index = 0; index < read->count; index++) {
        if (strcmp(read->connectors[index].id, plugin) == 0) {
            return read->connectors[index].manifest;
        }
    }
    return NULL;
}

/** `<action> of <plugin> failed (2026-12-31 09:05).` behind `before`; NULL when memory runs out. */
static char *with_run(const char *before, const cJSON *run, const known *read, const pages_clock *clock) {
    const char *plugin = declared_text(run, "plugin");
    const char *id = declared_text(run, "action");
    const cJSON *manifest = manifest_of(read, plugin);
    const cJSON *action = id == NULL ? NULL : declared_action(manifest, id);
    char moment[PAGES_MOMENT_SIZE];
    pages_moment(moment, clock, cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(run, "at")));
    return state_joined(before, action != NULL ? declared_label(action) : id != NULL ? id : "An action", " of ",
                        manifest != NULL ? declared_name(manifest) : plugin,
                        ending_named(declared_text(run, "ended"))->said, moment[0] == '\0' ? "" : " (", moment,
                        moment[0] == '\0' ? ". " : "). ", NULL);
}

/** The text of the runs that have a name, an empty one for none; NULL when memory runs out. */
static char *named_runs(const cJSON *runs, const known *read, const pages_clock *clock, sheet_role *role) {
    char *text = state_joined("", NULL);
    const cJSON *run = NULL;
    cJSON_ArrayForEach(run, runs) {
        if (text != NULL && declared_text(run, "plugin") != NULL) {
            char *longer = with_run(text, run, read, clock);
            spisor_memory_release(text);
            text = longer;
            *role = ending_named(declared_text(run, "ended"))->role == ROLE_DANGER ? ROLE_DANGER : *role;
        }
    }
    return text;
}

static int has_unnamed(const cJSON *runs) {
    const cJSON *run = NULL;
    cJSON_ArrayForEach(run, runs) {
        if (declared_text(run, "plugin") == NULL) {
            return 1;
        }
    }
    return 0;
}

char *untold_runs_said(const cJSON *runs, const known *read, const pages_clock *clock, sheet_role *role) {
    int is_unnamed = has_unnamed(runs);
    *role = is_unnamed ? ROLE_DANGER : ROLE_WARNING;
    char *named = named_runs(runs, read, clock, role);
    if (named == NULL) {
        return NULL;
    }
    const char *how_to_go_on = named[0] == '\0' ? "" : NOT_SHOWN;
    char *said = state_joined(is_unnamed ? UNTOLD_UNNAMED : "", is_unnamed && named[0] != '\0' ? " " : "", named,
                              how_to_go_on, NULL);
    spisor_memory_release(named);
    return said;
}

#include "pages/kept.h"

#include <string.h>

#include "definition_support.h"
#include "pages/declared.h"
#include "pages/flow.h"
#include "spisor/allocation.h"

#define UNNAMED "An action left something behind in its plugin's settings. Look through them and take out what you did not put there."

static int give_all(pages_flow *flow, const cJSON *input) {
    const cJSON *value = NULL;
    int is_whole = input != NULL;
    cJSON_ArrayForEach(value, input) {
        is_whole = is_whole && (!cJSON_IsString(value) || flow_put(flow, value->string, value->valuestring, NULL));
    }
    return is_whole;
}

/** @implNote The job's own input is asked, since its user may have left the flow it ran for. */
static char *without_secrets(const pages_job *job, const char *text) {
    pages_flow *given = spisor_memory_allocate_zeroed(1, sizeof *given);
    cJSON *input = cJSON_Parse(job->input);
    char *shown = NULL;
    if (given != NULL) {
        given->action = cJSON_Duplicate(job->declared, 1);
        shown = given->action != NULL && give_all(given, input) ? flow_without_secrets(given, text) : NULL;
    }
    flow_free(given);
    forebay_delete_overwritten(input);
    return shown;
}

/** What is kept, `added` behind it; NULL when memory runs out. */
static char *with_added(const pages_state *pages, const char *name, const char *added) {
    const char *before = pages->kept == NULL ? "" : pages->kept;
    return state_joined(before, before[0] == '\0' ? "" : " ", name, " left something behind: ", added, ".", NULL);
}

void kept_note(pages_job *job, const char *kept) {
    pages_state *pages = job->pages;
    char *shown = without_secrets(job, kept);
    spisor_mutex_lock(&pages->mutex);
    const connector *of = state_connector(pages, job->plugin);
    char *text = shown == NULL ? NULL : with_added(pages, of == NULL ? job->plugin : declared_name(of->manifest), shown);
    pages->has_unnamed_kept |= text == NULL;
    pages->is_kept_told = 0;
    if (text != NULL) {
        spisor_memory_release(pages->kept);
        pages->kept = text;
    }
    spisor_mutex_unlock(&pages->mutex);
    spisor_memory_release(shown);
}

static const char *behind(sheet *sheet, const char *notice, const char *kept) {
    size_t length = notice == NULL ? 0 : strlen(notice);
    const char *between = length > 0 && notice[length - 1] == '.' ? " " : ". ";
    return length == 0 ? kept : sheet_joined(sheet, notice, between, kept, NULL);
}

int kept_tell(pages_state *pages, sheet *sheet, const char *notice) {
    const char *kept = pages->kept != NULL ? pages->kept : UNNAMED;
    if (pages->kept == NULL && !pages->has_unnamed_kept) {
        return 0;
    }
    if (pages->kept != NULL && pages->has_unnamed_kept) {
        kept = sheet_joined(sheet, kept, " ", UNNAMED, NULL);
    }
    sheet_status(sheet, behind(sheet, notice, kept), ROLE_DANGER);
    pages->is_kept_told = !sheet->failed;
    return 1;
}

void kept_drop_told(pages_state *pages) {
    if (pages->is_kept_told) {
        kept_free(pages);
    }
}

void kept_free(pages_state *pages) {
    spisor_memory_release(pages->kept);
    pages->kept = NULL;
    pages->has_unnamed_kept = 0;
    pages->is_kept_told = 0;
}

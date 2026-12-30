#include "pages/reading.h"

#include <string.h>

#include "pages/declared.h"
#include "spisor/allocation.h"
#include "spisor/json_value.h"

#define CONNECTOR_CAPABILITY "forebay.connector"
#define CATALOG_PROBLEM "catalog"

char *reading_refusal(const spisor_refusal *refusal) {
    const char *detail = refusal->detail == NULL ? "it was refused without a reason" : refusal->detail;
    return refusal->fix == NULL ? state_joined(detail, NULL) : state_joined(detail, ". To do: ", refusal->fix, NULL);
}

static int reaches_services(const cJSON *manifest) {
    return declared_has(cJSON_GetObjectItemCaseSensitive(manifest, "capabilities"), "provides", CONNECTOR_CAPABILITY);
}

static int add_connector(known *known, const runtime_ui_session_plugin *plugin) {
    cJSON *manifest = NULL;
    if (spisor_json_of_value(plugin->description, &manifest) != SPISOR_OK) {
        return 0;
    }
    if (!reaches_services(manifest)) {
        cJSON_Delete(manifest);
        return 1;
    }
    connector *added = &known->connectors[known->count];
    added->id = spisor_memory_duplicate_text(plugin->id);
    added->manifest = manifest;
    known->count++;
    return added->id != NULL;
}

static int add_offered(known *known, const spisor_value *group) {
    cJSON *rows = NULL;
    if (group == NULL || group->kind != SPISOR_VALUE_LIST) {
        return 1;
    }
    if (spisor_json_of_value(group, &rows) != SPISOR_OK) {
        return 0;
    }
    for (cJSON *row = rows->child; row != NULL;) {
        cJSON *next = row->next;
        if (declared_has(row, "provides", CONNECTOR_CAPABILITY) && declared_text(row, "id") != NULL) {
            cJSON_AddItemToArray(known->offered, cJSON_DetachItemViaPointer(rows, row));
        }
        row = next;
    }
    cJSON_Delete(rows);
    return 1;
}

static size_t problems_in(const spisor_value *problems) {
    size_t count = 0;
    for (size_t index = 0; problems != NULL && problems->kind == SPISOR_VALUE_LIST && index < problems->count; index++) {
        const spisor_value *id = spisor_value_member(&problems->items[index], "id", strlen("id"));
        count += id != NULL && id->kind == SPISOR_VALUE_TEXT && strcmp(id->text, CATALOG_PROBLEM) != 0;
    }
    return count;
}

static int copy_session(known *known, const runtime_places_answer *places, const runtime_ui_session_answer *session) {
    known->connectors = spisor_memory_allocate_zeroed(session->plugin_count + 1, sizeof *known->connectors);
    known->offered = cJSON_CreateArray();
    known->cache = spisor_memory_duplicate_text(places->cache);
    known->state = spisor_memory_duplicate_text(places->state);
    known->problem_count = problems_in(session->problems);
    int is_whole = known->connectors != NULL && known->offered != NULL && known->cache != NULL && known->state != NULL;
    for (size_t index = 0; is_whole && index < session->plugin_count; index++) {
        is_whole = add_connector(known, &session->plugins[index]);
    }
    return is_whole && add_offered(known, session->detected) && add_offered(known, session->available);
}

static int read_session(const pages_state *pages, const runtime_places_answer *places, known *known, char **failure) {
    runtime_ui_session_argument argument = SPISOR_INIT(runtime_ui_session_argument);
    runtime_ui_session_answer session = SPISOR_INIT(runtime_ui_session_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.places = places;
    argument.loader = pages->host_id;
    argument.environment = pages->environment;
    argument.environment_count = pages->environment_count;
    spisor_status status = pages->ui->session(pages->ui->context, &argument, &session, &refusal);
    int is_read = status == SPISOR_OK && copy_session(known, places, &session);
    if (status != SPISOR_OK && status != SPISOR_OUT_OF_MEMORY) {
        *failure = reading_refusal(&refusal);
    }
    pages->ui->release_session_answer(pages->ui->context, &session);
    pages->ui->release_refusal(pages->ui->context, &refusal);
    return is_read;
}

int reading_of(const pages_state *pages, known *known, char **failure) {
    runtime_places_resolve_argument argument = SPISOR_INIT(runtime_places_resolve_argument);
    runtime_places_answer places = SPISOR_INIT(runtime_places_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.environment = pages->environment;
    argument.environment_count = pages->environment_count;
    *failure = NULL;
    spisor_status status = pages->places->resolve(pages->places->context, &argument, &places, &refusal);
    int is_read = status == SPISOR_OK && read_session(pages, &places, known, failure);
    if (status != SPISOR_OK && status != SPISOR_OUT_OF_MEMORY) {
        *failure = reading_refusal(&refusal);
    }
    if (!is_read) {
        known_free(known);
    }
    pages->places->release_answer(pages->places->context, &places);
    pages->places->release_refusal(pages->places->context, &refusal);
    return is_read;
}

static connector *of_id(known *known, const char *id) {
    for (size_t index = 0; index < known->count; index++) {
        if (strcmp(known->connectors[index].id, id) == 0) {
            return &known->connectors[index];
        }
    }
    return NULL;
}

void reading_keep_listings(known *from, known *to) {
    for (size_t index = 0; index < from->count; index++) {
        connector *before = &from->connectors[index];
        connector *now = of_id(to, before->id);
        if (now != NULL) {
            now->state = before->state;
            now->asking = before->asking;
            now->listing = before->listing;
            now->failure = before->failure;
            before->listing = NULL;
            before->failure = NULL;
            now->said = before->said;
            before->said = NULL;
        }
    }
}

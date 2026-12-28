#include "pages/untold_file.h"

#include <stdio.h>
#include <string.h>

#include "pages/state.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "spisor/json_write.h"
#include "store_file.h"

#define FORMAT 1
#define ENTRIES "untold"
#define LARGEST_BYTES 8192

typedef enum file_state { FILE_READ, FILE_LEFT_ALONE, FILE_OUT_OF_MEMORY } file_state;

static char *path_of(const char *state, const char *host_id) {
    return state_joined(state, "/hosts/", host_id, "/forebay/untold.json", NULL);
}

static cJSON *entries_in(const cJSON *document) {
    return cJSON_GetObjectItemCaseSensitive(document, ENTRIES);
}

static cJSON *empty_document(void) {
    cJSON *document = cJSON_CreateObject();
    if (cJSON_AddNumberToObject(document, "format", FORMAT) == NULL || cJSON_AddObjectToObject(document, ENTRIES) == NULL) {
        cJSON_Delete(document);
        return NULL;
    }
    return document;
}

/** The document of a small file, NULL for one that holds none. */
static file_state parse_file(const char *path, cJSON **document) {
    spisor_read_outcome outcome = SPISOR_READ_DONE;
    spisor_json_file_state state = SPISOR_JSON_FILE_ABSENT;
    size_t length = 0;
    uint8_t *bytes = spisor_read_file_reporting(path, &length, &outcome);
    if (bytes == NULL) {
        return outcome == SPISOR_READ_OUT_OF_MEMORY ? FILE_OUT_OF_MEMORY : FILE_LEFT_ALONE;
    }
    cJSON *read = spisor_parse_json_text(bytes, length, &state);
    const cJSON *format = cJSON_GetObjectItemCaseSensitive(read, "format");
    spisor_memory_release(bytes);
    if (state == SPISOR_JSON_FILE_OUT_OF_MEMORY || (cJSON_IsNumber(format) && format->valuedouble != FORMAT)) {
        cJSON_Delete(read);
        return state == SPISOR_JSON_FILE_OUT_OF_MEMORY ? FILE_OUT_OF_MEMORY : FILE_LEFT_ALONE;
    }
    if (!cJSON_IsNumber(format) || !cJSON_IsObject(entries_in(read))) {
        cJSON_Delete(read);
        read = NULL;
    }
    *document = read;
    return FILE_READ;
}

/** The file's document, an empty one for a file that is missing or damaged. */
static file_state read_document(const char *path, cJSON **document) {
    const spisor_file_presence presence = spisor_probe_file(path);
    file_state state = presence == SPISOR_FILE_OUT_OF_MEMORY ? FILE_OUT_OF_MEMORY : FILE_READ;
    if (presence == SPISOR_FILE_PRESENT || presence == SPISOR_FILE_UNKNOWN) {
        state = store_file_is_small(path, LARGEST_BYTES) ? parse_file(path, document) : FILE_LEFT_ALONE;
    }
    if (state == FILE_READ && *document == NULL) {
        *document = empty_document();
        state = *document == NULL ? FILE_OUT_OF_MEMORY : FILE_READ;
    }
    return state;
}

cJSON *untold_file_read(const char *state, const char *host_id) {
    char *path = path_of(state, host_id);
    cJSON *document = NULL;
    file_state read = path == NULL ? FILE_OUT_OF_MEMORY : read_document(path, &document);
    cJSON *entries = cJSON_DetachItemViaPointer(document, entries_in(document));
    cJSON_Delete(document);
    spisor_memory_release(path);
    return read == FILE_LEFT_ALONE ? cJSON_CreateObject() : entries;
}

/** Adds a copy under a key no entry has; 0 when memory runs out. */
static int add_entry(cJSON *entries, const cJSON *added) {
    char key[64];
    unsigned number = 0;
    do {
        snprintf(key, sizeof key, "%.0f-%u", cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(added, "at")), number++);
    } while (cJSON_HasObjectItem(entries, key));
    cJSON *copy = cJSON_Duplicate(added, 1);
    if (copy == NULL || !cJSON_AddItemToObject(entries, key, copy)) {
        cJSON_Delete(copy);
        return 0;
    }
    return 1;
}

static int change_entries(cJSON *entries, const cJSON *added, const cJSON *removed) {
    const cJSON *entry = NULL;
    int is_whole = 1;
    cJSON_ArrayForEach(entry, removed) {
        cJSON_DeleteItemFromObjectCaseSensitive(entries, entry->string);
    }
    cJSON_ArrayForEach(entry, added) {
        is_whole = is_whole && add_entry(entries, entry);
    }
    return is_whole;
}

/** The document's text, freed, without its oldest entries where it were too large; NULL when memory runs out. */
static char *small_text_of(cJSON *document) {
    cJSON *entries = entries_in(document);
    char *text = spisor_json_stringify_pretty(document);
    while (text != NULL && strlen(text) > LARGEST_BYTES && entries->child != NULL) {
        spisor_memory_release(text);
        cJSON_Delete(cJSON_DetachItemViaPointer(entries, entries->child));
        text = spisor_json_stringify_pretty(document);
    }
    return text;
}

static int change_locked(const char *path, const cJSON *added, const cJSON *removed) {
    cJSON *document = NULL;
    char *text = NULL;
    if (read_document(path, &document) == FILE_READ && change_entries(entries_in(document), added, removed)) {
        text = small_text_of(document);
    }
    int is_changed = text != NULL && spisor_replace_private_file(path, (const uint8_t *)text, strlen(text)) == SPISOR_OK;
    spisor_memory_release(text);
    cJSON_Delete(document);
    return is_changed;
}

static int is_registered(const char *state, const char *host_id) {
    char *registration = state_joined(state, "/hosts/", host_id, ".json", NULL);
    int is_there = registration != NULL && spisor_probe_file(registration) == SPISOR_FILE_PRESENT;
    spisor_memory_release(registration);
    return is_there;
}

int untold_file_change(const char *state, const char *host_id, const cJSON *added, const cJSON *removed) {
    char *path = is_registered(state, host_id) ? path_of(state, host_id) : NULL;
    spisor_lock *guard = NULL;
    int is_changed = path != NULL && store_file_lock_soon(path, &guard) == SPISOR_OK && change_locked(path, added, removed);
    spisor_unlock(guard);
    spisor_memory_release(path);
    return is_changed;
}

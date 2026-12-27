#include "store_file.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/file.h"

#define LOCK_SUFFIX ".lock"

/** The folder holding path, or NULL when path names a file in the current folder or the root. */
static char *folder_of(const char *path) {
    const char *separator = NULL;
    for (const char *cursor = path; *cursor != '\0'; cursor++) {
        if (*cursor == '/' || *cursor == '\\') {
            separator = cursor;
        }
    }
    if (separator == NULL || separator == path) {
        return NULL;
    }
    size_t length = (size_t)(separator - path);
    char *folder = spisor_memory_allocate(length + 1);
    if (folder != NULL) {
        memcpy(folder, path, length);
        folder[length] = '\0';
    }
    return folder;
}

spisor_status store_file_make_folder(const char *path) {
    char *folder = folder_of(path);
    spisor_file_presence presence = folder == NULL ? SPISOR_FILE_PRESENT : spisor_probe_file(folder);
    spisor_status made = SPISOR_OK;
    if (presence == SPISOR_FILE_MISSING || presence == SPISOR_FILE_UNKNOWN) {
        made = spisor_make_directories(folder);
    }
    spisor_memory_release(folder);
    return presence == SPISOR_FILE_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : made;
}

static char *lock_path_of(const char *path) {
    size_t length = strlen(path);
    char *joined = spisor_memory_allocate(length + sizeof LOCK_SUFFIX);
    if (joined != NULL) {
        memcpy(joined, path, length);
        memcpy(joined + length, LOCK_SUFFIX, sizeof LOCK_SUFFIX);
    }
    return joined;
}

spisor_status store_file_lock(const char *path, spisor_lock **guard) {
    spisor_status status = store_file_make_folder(path);
    char *lock_path = status == SPISOR_OK ? lock_path_of(path) : NULL;
    if (status == SPISOR_OK) {
        status = lock_path == NULL ? SPISOR_OUT_OF_MEMORY : spisor_lock_file(lock_path, guard);
    }
    spisor_memory_release(lock_path);
    return status;
}

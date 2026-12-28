#if !defined(_WIN32)
#define _DEFAULT_SOURCE
#endif

#include "store_file.h"

#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#include <time.h>
#endif

#include "spisor/allocation.h"
#include "spisor/file.h"

#define LOCK_SUFFIX ".lock"
#define LOCK_ATTEMPTS 6
#define LOCK_PAUSE_MILLISECONDS 20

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

static void pause_for(unsigned milliseconds) {
#if defined(_WIN32)
    Sleep(milliseconds);
#else
    const struct timespec pause = {0, (long)milliseconds * 1000000L};
    nanosleep(&pause, NULL);
#endif
}

static spisor_status try_for_a_while(const char *lock_path, spisor_lock **guard) {
    spisor_status status = spisor_try_lock_file(lock_path, guard);
    for (int attempt = 1; status == SPISOR_NONE && attempt < LOCK_ATTEMPTS; attempt++) {
        pause_for(LOCK_PAUSE_MILLISECONDS);
        status = spisor_try_lock_file(lock_path, guard);
    }
    return status;
}

typedef spisor_status (*lock_taker)(const char *lock_path, spisor_lock **guard);

static spisor_status lock_by(lock_taker take, const char *path, spisor_lock **guard) {
    spisor_status status = store_file_make_folder(path);
    char *lock_path = status == SPISOR_OK ? lock_path_of(path) : NULL;
    if (status == SPISOR_OK) {
        status = lock_path == NULL ? SPISOR_OUT_OF_MEMORY : take(lock_path, guard);
    }
    spisor_memory_release(lock_path);
    return status;
}

spisor_status store_file_lock(const char *path, spisor_lock **guard) {
    return lock_by(spisor_lock_file, path, guard);
}

spisor_status store_file_lock_soon(const char *path, spisor_lock **guard) {
    return lock_by(try_for_a_while, path, guard);
}

#if defined(_WIN32)
#define LONG_PATH_PREFIX L"\\\\?\\"
#define LONG_PATH_PREFIX_LENGTH 4

/** The UTF-8 path for the wide calls, freed, a full one in the form that may be longer than MAX_PATH; NULL when it cannot be. */
static wchar_t *wide_path_of(const char *path) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    size_t prefix = path[0] != '\0' && path[1] == ':' ? LONG_PATH_PREFIX_LENGTH : 0;
    wchar_t *wide = length == 0 ? NULL : spisor_memory_allocate(((size_t)length + prefix) * sizeof *wide);
    if (wide == NULL) {
        return NULL;
    }
    memcpy(wide, LONG_PATH_PREFIX, prefix * sizeof *wide);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide + prefix, length);
    for (wchar_t *cursor = wide + prefix; *cursor != L'\0'; cursor++) {
        *cursor = *cursor == L'/' ? L'\\' : *cursor;
    }
    return wide;
}

int store_file_is_small(const char *path, unsigned long largest) {
    wchar_t *wide = wide_path_of(path);
    WIN32_FILE_ATTRIBUTE_DATA found = {0};
    int is_found = wide != NULL && GetFileAttributesExW(wide, GetFileExInfoStandard, &found);
    spisor_memory_release(wide);
    return is_found && (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && found.nFileSizeHigh == 0 &&
           found.nFileSizeLow <= largest;
}
#else
int store_file_is_small(const char *path, unsigned long largest) {
    struct stat found;
    return stat(path, &found) == 0 && S_ISREG(found.st_mode) && (unsigned long long)found.st_size <= largest;
}
#endif

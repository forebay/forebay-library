#ifndef STORE_FILE_H
#define STORE_FILE_H

#include "spisor/lock.h"
#include "spisor/status.h"

/** Makes the folder path is in where it is missing: SPISOR_REFUSED when it cannot be made. */
spisor_status store_file_make_folder(const char *path);

/** Takes `<path>.lock`, made with its folder where they are missing: SPISOR_REFUSED when it cannot be taken. */
spisor_status store_file_lock(const char *path, spisor_lock **guard);

/** store_file_lock that waits a tenth of a second at most: SPISOR_NONE while another holder keeps it. */
spisor_status store_file_lock_soon(const char *path, spisor_lock **guard);

/** Whether path is a plain file, or a link to one, of at most `largest` bytes; 0 also when that cannot be told. */
int store_file_is_small(const char *path, unsigned long largest);

#endif

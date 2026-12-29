#ifndef STORE_DOCUMENT_H
#define STORE_DOCUMENT_H

#include "cJSON.h"
#include "spisor/lock.h"

/**
 * @file
 * A small record kept as a JSON object in a file of its own, {format, <member>: {...}}, which several programs read and write: it is
 * replaced as a whole and changed only under its lock.
 */

typedef enum store_document_status {
    STORE_DOCUMENT_READY,
    /** The file cannot be read, is cut short or cannot be written, or a newer version wrote it, which is left as it is. */
    STORE_DOCUMENT_UNUSABLE,
    /** Another program keeps the file's lock, so nothing was written. */
    STORE_DOCUMENT_LOCKED,
    STORE_DOCUMENT_OUT_OF_MEMORY
} store_document_status;

/** What a document is known by: the format it is written in and the member its entries are in. */
typedef struct store_document_kind {
    int format;
    const char *member;
} store_document_kind;

/**
 * The file's document to delete, or an empty one, *is_damaged telling whether there is a file, which is cut short. One that cannot be
 * opened is UNUSABLE and has none, so that nobody writes over what they could not see.
 */
store_document_status store_document_read(const char *path, const store_document_kind *kind, cJSON **document, int *is_damaged);

/** The document of a file that is to be changed, with its lock, which is tried for a tenth of a second; both are the caller's to free. */
store_document_status store_document_open(const char *path, const store_document_kind *kind, spisor_lock **guard, cJSON **document);

store_document_status store_document_write(const char *path, const cJSON *document);

/** What is wrong with a file of that status, said of it: "is locked by another program". */
const char *store_document_problem(store_document_status status);

#endif

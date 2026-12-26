#ifndef FOREBAY_PAGES_ID_SET_H
#define FOREBAY_PAGES_ID_SET_H

#include <stddef.h>

/** @file The ids that stand on a sheet, found in the same time however many there are. */

/** Empty when zeroed. The ids are not its own and must outlive it. */
typedef struct id_set {
    const char **slots;
    size_t capacity;
    size_t count;
} id_set;

typedef enum id_set_added { ID_ADDED, ID_STANDS_ALREADY, ID_SET_OUT_OF_MEMORY } id_set_added;

id_set_added id_set_add(id_set *set, const char *id);

/** Frees the set and leaves it empty. */
void id_set_free(id_set *set);

#endif

#ifndef SERVICE_NAMES_H
#define SERVICE_NAMES_H

#include <string.h>

/** The word a service's C names carry for its id: `forebay_<word>_definition`. */
static inline const char *service_word(const char *id) {
    static const char namespace_prefix[] = "forebay.";
    if (strcmp(id, "forebay.flow.0") == 0) {
        return "routing";
    }
    if (strcmp(id, "forebay.pages.0") == 0) {
        return "pages";
    }
    return strncmp(id, namespace_prefix, sizeof namespace_prefix - 1) == 0 ? id + sizeof namespace_prefix - 1 : id;
}

#endif

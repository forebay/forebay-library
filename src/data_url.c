#include "data_url.h"

#include <string.h>

#include "spisor/allocation.h"

static const char SCHEME[] = "data:";
static const char BASE64_MARK[] = ";base64";
static const char BASE64_SEPARATOR[] = ";base64,";

int data_url_split(const char *url, size_t *media_type_length, const char **data) {
    size_t scheme_length = sizeof SCHEME - 1;
    if (url == NULL || strncmp(url, SCHEME, scheme_length) != 0) {
        return 0;
    }
    const char *comma = strchr(url, ',');
    if (comma == NULL) {
        return 0;
    }
    const char *header = url + scheme_length;
    size_t mark_length = sizeof BASE64_MARK - 1;
    for (const char *at = header; at + mark_length <= comma; at++) {
        if (memcmp(at, BASE64_MARK, mark_length) == 0) {
            *media_type_length = (size_t)(at - header);
            *data = comma + 1;
            return 1;
        }
    }
    return 0;
}

char *data_url_join(const char *media_type, const char *data) {
    size_t scheme_length = sizeof SCHEME - 1;
    size_t separator_length = sizeof BASE64_SEPARATOR - 1;
    size_t media_type_length = strlen(media_type);
    size_t data_length = strlen(data);
    char *url = spisor_memory_allocate(scheme_length + media_type_length + separator_length + data_length + 1);
    if (url == NULL) {
        return NULL;
    }
    char *at = url;
    memcpy(at, SCHEME, scheme_length);
    at += scheme_length;
    memcpy(at, media_type, media_type_length);
    at += media_type_length;
    memcpy(at, BASE64_SEPARATOR, separator_length);
    at += separator_length;
    memcpy(at, data, data_length + 1);
    return url;
}

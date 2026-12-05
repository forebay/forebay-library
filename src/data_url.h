#ifndef DATA_URL_H
#define DATA_URL_H

#include <stddef.h>

/**
 * Splits a `data:<media type>;base64,<data>` URL: the media type is the `media_type_length` bytes at `url + 5`, the
 * text between `data:` and the first `;base64` before the first comma, and the data is all after that comma.
 *
 * @return 1 for such a URL, setting `*media_type_length` and `*data`; 0 for any other, NULL among it.
 */
int data_url_split(const char *url, size_t *media_type_length, const char **data);

/** The `data:<media type>;base64,<data>` URL, freed with spisor_memory_release; NULL when memory runs out. */
char *data_url_join(const char *media_type, const char *data);

#endif

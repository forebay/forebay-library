#ifndef DATA_URL_H
#define DATA_URL_H

#include <stddef.h>

/**
 * Splits a `data:<media type>;base64,<data>` URL whose first comma follows `;base64` exactly: the media type is the
 * `media_type_length` bytes at `url + 5`, every parameter before `;base64` kept as it is, and the data all after it.
 *
 * @return 1 for such a URL, setting `*media_type_length` and `*data`; 0 for any other, NULL among it.
 */
int data_url_split(const char *url, size_t *media_type_length, const char **data);

/** The `data:<media type>;base64,<data>` URL, freed with spisor_memory_release; NULL when memory runs out. */
char *data_url_join(const char *media_type, const char *data);

#endif

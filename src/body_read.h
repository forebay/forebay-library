#ifndef BODY_READ_H
#define BODY_READ_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "spisor/status.h"
#include "wire_reader.h"
#include "wire_refusal.h"

/** One read of a wire body into the reader's storage, and why the body is refused, NULL while it is not. */
typedef struct body_reading {
    wire_reader reader;
    const wire_refusal_reason *refused;
} body_reading;

/** Reads a parsed body into IR in the reading's storage, answering the IR; NULL once memory has run out. */
typedef const void *(*body_reader)(body_reading *reading, const cJSON *root);

/**
 * Parses `length` bytes and reads them with `read`, keeping unconsumed wire members under `extra_key`; `*result`
 * and `*storage` are set only when the answer is OK.
 *
 * @return OK; MALFORMED for bytes NULL beside a length, for bytes that are not JSON this library can read, and with
 * the refusal of the reason the reader gave; OUT_OF_MEMORY.
 */
spisor_status body_read(const uint8_t *bytes, size_t length, body_reader read, const char *extra_key,
                        const void **result, void **storage, spisor_refusal *refusal);

#endif

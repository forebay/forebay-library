#ifndef BODY_READ_H
#define BODY_READ_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "spisor/status.h"
#include "wire_reader.h"
#include "wire_refusal.h"

/**
 * One read of a wire body into the reader's storage, why the body is refused, NULL while it is not, and who gave it,
 * for a service whose blocks say so, else NULL.
 */
typedef struct body_reading {
    wire_reader reader;
    const wire_refusal_reason *refused;
    const char *origin;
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

/** body_read of a body `origin` gave, with nothing it does not consume kept. */
spisor_status body_read_of(const uint8_t *bytes, size_t length, body_reader read, const char *origin,
                           const void **result, void **storage, spisor_refusal *refusal);

/** Whether a text is JSON this library can read; 0 too once memory has run out, which the reading says. */
int body_text_is_json(body_reading *reading, const char *text);

/**
 * The input of a tool call's arguments text, read as JSON, "" the empty object a tool called with no arguments gets;
 * NULL, the reading refused with `unreadable`, for text that is no JSON this library can read.
 */
const spisor_value *body_read_arguments(body_reading *reading, const char *arguments,
                                        const wire_refusal_reason *unreadable);

#endif

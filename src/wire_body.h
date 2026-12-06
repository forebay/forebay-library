#ifndef WIRE_BODY_H
#define WIRE_BODY_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "spisor/status.h"
#include "wire_writer.h"

/** The bytes an answer holds and the storage chain they live in. */
typedef struct wire_text {
    const uint8_t *bytes;
    size_t length;
    void *storage;
} wire_text;

/** A copy of `length` bytes, a NUL after them, in a new storage chain; 0 when memory runs out, `*text` unchanged. */
int wire_text_copy(const uint8_t *bytes, size_t length, wire_text *text);

/**
 * The JSON text of a wire object the writer built, which it deletes, into `*text`; or what the writer failed with:
 * MALFORMED with the refusal of the problem it found, or OUT_OF_MEMORY. `*text` is set only when OK.
 */
spisor_status wire_body_text(const wire_writer *writer, cJSON *wire, wire_text *text, spisor_refusal *refusal);

#endif

#ifndef EVENT_FEED_H
#define EVENT_FEED_H

#include <stddef.h>
#include <stdint.h>

#include "byte_buffer.h"
#include "forebay/ir.h"
#include "sse_frames.h"
#include "spisor/status.h"
#include "wire_reader.h"
#include "wire_refusal.h"

/** The error type of a stream that breaks its format's order, and what it says of the two ways a stream does. */
#define EVENT_FEED_INVALID_STREAM "invalid_stream"
#define EVENT_FEED_CONTENT_AFTER_FINISH "the stream sent content after its finish reason"
#define EVENT_FEED_ENDED_BEFORE_FINISH "the stream ended before its finish reason"

/** What ends the arguments of a call that was cut off: no JSON, whatever came before it, so nobody takes it for whole. */
#define EVENT_FEED_CUT_ARGUMENTS "{"

/**
 * One feed of an SSE stream being read into IR events: the events so far, as forebay_ir_event structs in `events`,
 * their texts in the storage chain `reader` fills, and why the feed is refused, NULL while it is not. A service's own
 * feed begins with one, so a pointer to either is a pointer to both. Once memory has run out the reader says so and
 * nothing more is added.
 */
typedef struct event_feed {
    void *storage;
    wire_reader reader;
    byte_buffer events;
    const wire_refusal_reason *refused;
} event_feed;

/**
 * An empty feed, its reader filling its storage and keeping unconsumed wire members under `extra_key`; the feed must
 * not move afterwards.
 */
void event_feed_begin(event_feed *feed, const char *extra_key);

/** The next event of the feed, zeroed, of `kind`, valid until the next one is added; NULL once memory has run out. */
forebay_ir_event *event_feed_add(event_feed *feed, uint32_t kind);

/** Adds an error event of static `type` and `message`. */
void event_feed_add_error(event_feed *feed, const char *type, const char *message);

/** Adds the events of one frame's payload, `length` bytes of text. */
typedef void (*event_feed_payload)(event_feed *feed, const char *payload, size_t length);

/** Adds the events the end of the stream yields. */
typedef void (*event_feed_end)(event_feed *feed);

/**
 * Reads every frame the scan completes with `payload`, then, when `ends` is 1, the end with `end`, and answers the
 * events as an array in the feed's storage, handing the storage to `*storage`. The events buffer is freed whatever
 * the answer; on anything but OK the storage is too.
 *
 * @return OK; MALFORMED with the refusal of the reason the service gave; OUT_OF_MEMORY.
 */
spisor_status event_feed_run(event_feed *feed, sse_frame_scan *scan, int ends, event_feed_payload payload,
                             event_feed_end end, const forebay_ir_event **events, size_t *count, void **storage,
                             spisor_refusal *refusal);

#endif

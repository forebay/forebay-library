#ifndef SSE_FRAMES_H
#define SSE_FRAMES_H

#include <stddef.h>
#include <stdint.h>

#include "byte_buffer.h"

/**
 * The text of an SSE stream not yet read: the frame not yet ended, from its first line. Every line before
 * `line_start` ended, none of them blank; the line from `line_start` on has no LF yet. All zero is a stream not begun,
 * and spisor_memory_release frees `text.bytes`.
 */
typedef struct sse_pending {
    byte_buffer text;
    size_t line_start;
    /** Whether a frame was completed, after which no byte order mark can come. */
    int is_past_first;
} sse_pending;

/**
 * One pass over the pending text and a piece copied after it, finding the frames they complete, as the translators'
 * SseFrameBuffer splits them: a line ends at LF, a frame at a blank line. Beginning one may give the pending text more
 * room, its text kept; nothing else changes until sse_frames_commit, so a pass abandoned for want of memory leaves
 * the pending text reading as it did.
 *
 * @implNote The piece is copied past the pending text's `length`, into room it already holds, so the pending text
 * itself is never written before the commit. The search for the next LF starts where the last pass stopped, since
 * the pending line holds none, so a stream fed one byte at a time is read in linear time.
 */
typedef struct sse_frame_scan {
    const uint8_t *text;
    size_t end;
    size_t frame_start;
    size_t line_start;
    size_t search_from;
    int is_past_first;
} sse_frame_scan;

/** One frame a scan completed: its lines are the text from `start` to `end`, each ending at an LF. */
typedef struct sse_frame {
    size_t start;
    size_t end;
} sse_frame;

/**
 * Begins a scan over the pending text and `bytes` of `length`, followed, when `ends` is 1, by the blank line that ends
 * a stream, so a last line and a last frame complete as the translator's flush completes them.
 *
 * @return 1, or 0 when memory for the copy runs out, the pending text unchanged.
 */
int sse_frames_begin(sse_pending *pending, const uint8_t *bytes, size_t length, int ends,
                     sse_frame_scan *scan);

/** The next frame the scan completes, 0 when no more are complete; the first of a stream without its byte order mark. */
int sse_frames_next(sse_frame_scan *scan, sse_frame *frame);

/**
 * A frame's payload: the text of its `data:` lines, each without the field name and one space after it, joined with
 * LF; freed with spisor_memory_release.
 *
 * @return the payload, NULL with `*out_of_memory` 0 for a frame of no data lines or an empty payload, which yields
 * nothing, and NULL with `*out_of_memory` 1 when memory runs out.
 */
char *sse_frame_payload(const sse_frame_scan *scan, const sse_frame *frame, size_t *length,
                        int *out_of_memory);

/** Keeps the text after the last frame the scan completed as the pending text. Never allocates. */
void sse_frames_commit(sse_pending *pending, const sse_frame_scan *scan);

#endif

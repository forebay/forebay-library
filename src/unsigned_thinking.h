#ifndef UNSIGNED_THINKING_H
#define UNSIGNED_THINKING_H

#include <stddef.h>
#include <stdint.h>

#include "forebay/ir.h"

/**
 * @file
 * The thinking blocks of a stream that are open and have no signature yet. A client learns a signature only from a frame of its own,
 * so whether a block needs a mark is known as it ends.
 */

/** The blocks by their index in the answer, all zero for none; release `indexes`. */
typedef struct unsigned_thinking {
    uint64_t *indexes;
    size_t count;
} unsigned_thinking;

/** Copies the blocks with room for as many more as there are events to note; 0 when memory runs out. */
int unsigned_thinking_copy(const unsigned_thinking *from, size_t event_count, unsigned_thinking *copy);

/**
 * Notes what the event does to a block; answers whether the block's mark is due with it: at the first part of its signature, at
 * its end when nobody signed it, or at its start when it arrives whole.
 */
int unsigned_thinking_mark_is_due(unsigned_thinking *blocks, const forebay_ir_event *event);

#endif

#ifndef ANTHROPIC_UNSIGNED_H
#define ANTHROPIC_UNSIGNED_H

#include <stddef.h>
#include <stdint.h>

#include "forebay/ir.h"

/**
 * @file
 * The thinking blocks of a stream that are open and have no signature yet. A client learns a signature only from a frame of its own,
 * so whether a block needs a mark is known as it ends.
 */

/** The blocks by their index in the answer, all zero for none; release `indexes`. */
typedef struct anthropic_unsigned {
    uint64_t *indexes;
    size_t count;
} anthropic_unsigned;

/** Copies the blocks with room for as many more as there are events to note; 0 when memory runs out. */
int anthropic_unsigned_copy(const anthropic_unsigned *from, size_t event_count, anthropic_unsigned *copy);

/**
 * Notes what the event does to a block; answers whether the block's mark is due with it: at the first part of its signature, at
 * its end when nobody signed it, or at its start when it arrives whole.
 */
int anthropic_unsigned_mark_is_due(anthropic_unsigned *blocks, const forebay_ir_event *event);

#endif

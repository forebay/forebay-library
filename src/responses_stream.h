#ifndef RESPONSES_STREAM_H
#define RESPONSES_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "event_feed.h"
#include "forebay/responses.h"
#include "index_map.h"
#include "responses_codec.h"
#include "sse_frames.h"

/**
 * What a stream being read remembers between frames: whether the message started and the stream ended, whether a tool
 * was called, the next block's index, the block of each content by its place, the blocks that closed, the tool calls
 * whose arguments came in deltas, the calls themselves by their item, and the place of the last text of thinking, to tell one text from the next.
 */
typedef struct responses_decode_state {
    uint32_t message_started;
    uint32_t ended;
    uint32_t calls_a_tool;
    uint64_t next_block_index;
    index_map blocks;
    index_map closed;
    index_map written;
    index_map calls;
    uint32_t has_thought;
    uint64_t thought_item;
    uint64_t thought_part;
} responses_decode_state;

struct forebay_responses_stream_decoder {
    sse_pending pending;
    responses_decode_state state;
};

/** One feed of a stream being read, and a copy of the decoder's state that becomes its own only when the feed works. */
typedef struct responses_decode_feed {
    event_feed base;
    responses_decode_state state;
    const responses_decode_state *held;
    const char *origin;
} responses_decode_feed;

/** Adds the events of one frame's payload, `length` bytes of text, to the feed. */
void responses_decode_payload(responses_decode_feed *feed, const char *payload, size_t length);

/** Adds the error of a stream that stopped before its own end; nothing for one that ended. */
void responses_decode_end(responses_decode_feed *feed);

#endif

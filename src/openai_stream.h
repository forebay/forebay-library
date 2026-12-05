#ifndef OPENAI_STREAM_H
#define OPENAI_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "byte_buffer.h"
#include "forebay/ir.h"
#include "forebay/openai.h"
#include "index_map.h"
#include "sse_frames.h"
#include "wire_reader.h"
#include "wire_writer.h"

/**
 * What a stream being read remembers between frames: whether the message started and its delta was written, the stop
 * reason and usage the message delta will carry, the next block index, the open text and thinking blocks, the block of
 * each tool call index, and the open blocks in the order they opened.
 */
typedef struct openai_decode_state {
    uint32_t message_started;
    uint32_t message_delta_sent;
    const char *pending_stop_reason;
    uint32_t has_pending_usage;
    forebay_ir_usage pending_usage;
    uint64_t next_block_index;
    uint32_t has_text_block;
    uint64_t text_block_index;
    uint32_t has_thinking_block;
    uint64_t thinking_block_index;
    index_map tool_blocks;
    index_map open_blocks;
} openai_decode_state;

struct forebay_openai_stream_decoder {
    sse_pending pending;
    openai_decode_state state;
};

/**
 * One feed of a stream being read: the events it completed so far, as forebay_ir_event structs in `events`, their
 * texts in the reader's storage, and a copy of the decoder's state that becomes the decoder's only when the feed
 * succeeds. Once memory has run out the reader says so and nothing more is added.
 */
typedef struct openai_decode_feed {
    wire_reader reader;
    byte_buffer events;
    openai_decode_state state;
    const openai_decode_state *held;
} openai_decode_feed;

/** Adds the events of one frame's payload, `length` bytes of text, to the feed. */
void openai_decode_payload(openai_decode_feed *feed, const char *payload, size_t length);

/**
 * What a stream being written remembers between events: the message start's `id` and `model`, each chunk carries,
 * and the call number of each tool use block's index.
 */
typedef struct openai_encode_state {
    char *id;
    char *model;
    index_map tool_calls;
    uint64_t next_tool_call;
} openai_encode_state;

struct forebay_openai_stream_encoder {
    openai_encode_state state;
};

/**
 * One feed of a stream being written: the SSE text so far and a copy of the encoder's state, whose texts and map are
 * its own once changed, that becomes the encoder's only when the feed succeeds.
 */
typedef struct openai_encode_feed {
    byte_buffer text;
    openai_encode_state state;
    const openai_encode_state *held;
} openai_encode_feed;

/**
 * Appends the SSE text of one event that ir_check_events accepted.
 *
 * @return OK; MALFORMED with the writer's member set in `*writer`; OUT_OF_MEMORY.
 */
spisor_status openai_encode_event(openai_encode_feed *feed, const forebay_ir_event *event, wire_writer *writer);

/** Ends an encode feed, keeping its state as the encoder's when `keep` is 1 and freeing what it took otherwise. */
void openai_encode_settle(openai_encode_state *held, openai_encode_state *copy, int keep);

#endif

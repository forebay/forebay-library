#ifndef OPENAI_STREAM_H
#define OPENAI_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "byte_buffer.h"
#include "forebay/ir.h"
#include "forebay/openai.h"
#include "index_map.h"
#include "openai_codec.h"
#include "sse_frames.h"
#include "wire_reader.h"
#include "wire_writer.h"

/**
 * What a stream being read remembers between frames: whether the message started, a finish reason came, its delta was
 * written and the stream ended, the stop reason the message delta will carry and the JSON text of the usage it will,
 * read again in the feed that writes it, the next block index, the open text and thinking blocks, the block of each
 * tool call index, and the open blocks in the order they opened.
 *
 * @implNote The usage is kept as text, not as IR, because an IR usage's extensions live in the storage of the feed that
 * read it, which its answer's release frees before a later feed writes the message delta.
 */
typedef struct openai_decode_state {
    uint32_t message_started;
    uint32_t finished;
    uint32_t message_delta_sent;
    uint32_t ended;
    const char *pending_stop_reason;
    char *pending_usage;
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
    const openai_refusal *refused;
} openai_decode_feed;

/** Adds the events of one frame's payload, `length` bytes of text, to the feed. */
void openai_decode_payload(openai_decode_feed *feed, const char *payload, size_t length);

/**
 * Adds what the end of the stream yields when no `[DONE]` came: the message delta and stop after a finish reason, else
 * an error naming the truncation; nothing once the stream ended.
 */
void openai_decode_end(openai_decode_feed *feed);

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

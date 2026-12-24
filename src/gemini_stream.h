#ifndef GEMINI_STREAM_H
#define GEMINI_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "byte_buffer.h"
#include "event_feed.h"
#include "forebay/gemini.h"
#include "forebay/ir.h"
#include "gemini_codec.h"
#include "sse_frames.h"
#include "wire_writer.h"

/**
 * What a stream being read remembers between frames: whether the message started, a finish reason came and the
 * stream ended, whether a function call came, the open block and its kind and index, the next block index, the
 * JSON text of the usage the frames gave, merged member by member, which the message delta reads, and the JSON text of
 * every function call id the stream used, its own or one given, so a given id never repeats one.
 *
 * @implNote The usage is kept as text, not as IR, because an IR usage's extensions live in the storage of the feed
 * that read it, which its answer's release frees before a later feed writes the message delta.
 */
typedef struct gemini_decode_state {
    uint32_t started;
    uint32_t finished;
    uint32_t ended;
    uint32_t saw_tool_use;
    uint32_t block_open;
    uint32_t block_kind;
    uint64_t index;
    uint64_t next_index;
    char *usage;
    char *used_ids;
} gemini_decode_state;

struct forebay_gemini_stream_decoder {
    sse_pending pending;
    gemini_decode_state state;
};

/** One feed of a stream being read, and a copy of the decoder's state that becomes its own only when the feed works. */
typedef struct gemini_decode_feed {
    event_feed base;
    gemini_decode_state state;
    const gemini_decode_state *held;
} gemini_decode_feed;

/** Adds the events of one frame's payload, `length` bytes of text, to the feed. */
void gemini_decode_payload(gemini_decode_feed *feed, const char *payload, size_t length);

/** Adds what the end of the stream yields: an error naming the truncation when no finish reason came. */
void gemini_decode_end(gemini_decode_feed *feed);

/**
 * A tool use whose block is open: its block index, its id (NULL for one read from its name), its name, whether its args
 * were absent, the JSON text of the part's and the function call's other members, and its input deltas joined.
 */
typedef struct gemini_open_tool {
    uint64_t index;
    char *id;
    char *name;
    uint32_t args_absent;
    char *part_extra;
    char *inner_extra;
    byte_buffer input;
} gemini_open_tool;

/**
 * What a stream being written remembers between events: the message start's `id` and `model`, which each chunk
 * carries, its usage counts, which the final usage carries where the message delta has none, and every open tool use,
 * so calls whose blocks are open at once each arrive whole, and whether one was left out since its arguments are no JSON.
 */
typedef struct gemini_encode_state {
    char *id;
    char *model;
    forebay_ir_usage start_usage;
    gemini_open_tool *tools;
    size_t tool_count;
    uint32_t has_unreadable_call;
} gemini_encode_state;

struct forebay_gemini_stream_encoder {
    gemini_encode_state state;
};

/** One feed of a stream being written: the SSE text so far and a copy of the encoder's state, all its own. */
typedef struct gemini_encode_feed {
    byte_buffer text;
    gemini_encode_state state;
} gemini_encode_feed;

/** A copy of a state owning copies of everything it holds; 0 when memory runs out, nothing then held. */
int gemini_encode_state_copy(const gemini_encode_state *state, gemini_encode_state *copy);

/** Frees what a state holds. */
void gemini_encode_state_release(gemini_encode_state *state);

/**
 * Appends the SSE text of one event that ir_check_events accepted.
 *
 * @return OK; MALFORMED with `*problem` set; OUT_OF_MEMORY.
 */
spisor_status gemini_encode_event(gemini_encode_feed *feed, const forebay_ir_event *event, ir_problem *problem);

#endif

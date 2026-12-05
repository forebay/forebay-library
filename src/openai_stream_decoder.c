#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "openai_operations.h"
#include "openai_stream.h"
#include "spisor/allocation.h"
#include "wire_refusal.h"

#define DECODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_stream_decode_argument, length)
#define EVENTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_openai_events_answer, storage)

spisor_status openai_stream_decoder_open(void *context, forebay_openai_stream_decoder **decoder,
                                         spisor_refusal *refusal) {
    (void)context;
    if (decoder == NULL || *decoder != NULL) {
        return spisor_refuse_shape(refusal, "openai's stream_decoder_open");
    }
    forebay_openai_stream_decoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *decoder = opened;
    return SPISOR_OK;
}

/**
 * The payload of one frame added to the feed; 0 once memory has run out.
 *
 * @implNote A frame cut short by a dropped connection is not JSON and yields nothing, as a frame of no object does.
 */
static int decode_frame(openai_decode_feed *feed, const sse_frame_scan *scan, const sse_frame *frame) {
    size_t length = 0;
    int out_of_memory = 0;
    char *payload = sse_frame_payload(scan, frame, &length, &out_of_memory);
    feed->reader.out_of_memory |= out_of_memory;
    if (payload != NULL) {
        openai_decode_payload(feed, payload, length);
    }
    spisor_memory_release(payload);
    return !feed->reader.out_of_memory;
}

/** The feed's events as an array in its storage, into the answer; 0 when memory runs out. */
static int answer_events(openai_decode_feed *feed, forebay_openai_events_answer *answer) {
    size_t count = feed->events.length / sizeof(forebay_ir_event);
    forebay_ir_event *events = wire_take(&feed->reader, count, sizeof *events);
    if (count > 0 && events == NULL) {
        return 0;
    }
    if (count > 0) {
        memcpy(events, feed->events.bytes, feed->events.length);
    }
    answer->events = events;
    answer->event_count = count;
    return 1;
}

static void settle(forebay_openai_stream_decoder *decoder, openai_decode_feed *feed, int keep) {
    if (feed->state.pending_usage != decoder->state.pending_usage) {
        spisor_memory_release(keep ? decoder->state.pending_usage : feed->state.pending_usage);
    }
    index_map_settle(&decoder->state.tool_blocks, &feed->state.tool_blocks, keep);
    index_map_settle(&decoder->state.open_blocks, &feed->state.open_blocks, keep);
    if (keep) {
        index_map tool_blocks = decoder->state.tool_blocks;
        index_map open_blocks = decoder->state.open_blocks;
        decoder->state = feed->state;
        decoder->state.tool_blocks = tool_blocks;
        decoder->state.open_blocks = open_blocks;
    }
    spisor_memory_release(feed->events.bytes);
}

/** Feeds a piece, then the end of the stream when `ends` is 1; the decoder changes only when the answer is OK. */
static spisor_status decode_piece(const forebay_openai_stream_decode_argument *argument, int ends,
                                  forebay_openai_events_answer *answer, spisor_refusal *refusal,
                                  const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, DECODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, EVENTS_ANSWER_SHAPE, answer->event_count)) {
        return spisor_refuse_shape(refusal, operation);
    }
    forebay_openai_stream_decoder *decoder = argument->decoder;
    if (decoder == NULL) {
        return forebay_refuse_member(refusal, "decoder", "a decoder stream_decoder_open answered");
    }
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    sse_frame_scan scan;
    if (!sse_frames_begin(&decoder->pending, argument->bytes, argument->length, ends, &scan)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    void *storage = NULL;
    openai_decode_feed feed = {{&storage, 0}, {NULL, 0, 0}, decoder->state, &decoder->state, NULL};
    sse_frame frame;
    int decoded = 1;
    while (decoded && feed.refused == NULL && sse_frames_next(&scan, &frame)) {
        decoded = decode_frame(&feed, &scan, &frame);
    }
    if (decoded && feed.refused == NULL && ends) {
        openai_decode_end(&feed);
        decoded = !feed.reader.out_of_memory;
    }
    if (!decoded || feed.refused != NULL || !answer_events(&feed, answer)) {
        const openai_refusal *refused = decoded ? feed.refused : NULL;
        settle(decoder, &feed, 0);
        forebay_storage_release(storage);
        answer->events = NULL;
        answer->event_count = 0;
        return refused == NULL ? SPISOR_OUT_OF_MEMORY
                               : spisor_refuse_as(refusal, SPISOR_MALFORMED, refused->detail, refused->fix);
    }
    sse_frames_commit(&decoder->pending, &scan);
    settle(decoder, &feed, 1);
    answer->storage = storage;
    return SPISOR_OK;
}

spisor_status openai_stream_decode(void *context, const forebay_openai_stream_decode_argument *argument,
                                   forebay_openai_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 0, answer, refusal, "openai's stream_decode");
}

spisor_status openai_stream_decode_finish(void *context, const forebay_openai_stream_decode_argument *argument,
                                          forebay_openai_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 1, answer, refusal, "openai's stream_decode_finish");
}

OPENAI_RELEASE_ANSWER(openai_release_events, forebay_openai_events_answer, EVENTS_ANSWER_SHAPE)

void openai_release_stream_decoder(void *context, forebay_openai_stream_decoder *decoder) {
    (void)context;
    if (decoder != NULL) {
        spisor_memory_release(decoder->pending.text.bytes);
        spisor_memory_release(decoder->state.tool_blocks.entries);
        spisor_memory_release(decoder->state.open_blocks.entries);
        spisor_memory_release(decoder->state.pending_usage);
        spisor_memory_release(decoder);
    }
}

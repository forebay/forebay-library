#include "definition_support.h"
#include "responses_operations.h"
#include "responses_stream.h"
#include "spisor/allocation.h"
#include "wire_refusal.h"

#define DECODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_stream_decode_argument, origin)
#define EVENTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_responses_events_answer, storage)

spisor_status responses_stream_decoder_open(void *context, forebay_responses_stream_decoder **decoder,
                                            spisor_refusal *refusal) {
    (void)context;
    if (decoder == NULL || *decoder != NULL) {
        return spisor_refuse_shape(refusal, "responses' stream_decoder_open");
    }
    *decoder = spisor_memory_allocate_zeroed(1, sizeof **decoder);
    return *decoder == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static void read_payload(event_feed *feed, const char *payload, size_t length) {
    responses_decode_payload((responses_decode_feed *)feed, payload, length);
}

static void read_end(event_feed *feed) {
    responses_decode_end((responses_decode_feed *)feed);
}

static void settle(forebay_responses_stream_decoder *decoder, responses_decode_feed *feed, int keep) {
    index_map_settle(&decoder->state.blocks, &feed->state.blocks, keep);
    index_map_settle(&decoder->state.closed, &feed->state.closed, keep);
    index_map_settle(&decoder->state.written, &feed->state.written, keep);
    index_map_settle(&decoder->state.calls, &feed->state.calls, keep);
    if (keep) {
        feed->state.blocks = decoder->state.blocks;
        feed->state.closed = decoder->state.closed;
        feed->state.written = decoder->state.written;
        feed->state.calls = decoder->state.calls;
        decoder->state = feed->state;
    }
}

/** Feeds a piece, then the end of the stream when `ends` is 1; the decoder changes only when the answer is OK. */
static spisor_status decode_piece(const forebay_responses_stream_decode_argument *argument, int ends,
                                  forebay_responses_events_answer *answer, spisor_refusal *refusal,
                                  const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, DECODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, EVENTS_ANSWER_SHAPE, answer->event_count)) {
        return spisor_refuse_shape(refusal, operation);
    }
    forebay_responses_stream_decoder *decoder = argument->decoder;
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
    responses_decode_feed feed;
    event_feed_begin(&feed.base, NULL);
    feed.state = decoder->state;
    feed.held = &decoder->state;
    feed.origin = argument->origin;
    spisor_status status = event_feed_run(&feed.base, &scan, ends, read_payload, read_end, &answer->events,
                                          &answer->event_count, &answer->storage, refusal);
    if (status == SPISOR_OK) {
        sse_frames_commit(&decoder->pending, &scan);
    }
    settle(decoder, &feed, status == SPISOR_OK);
    return status;
}

spisor_status responses_stream_decode(void *context, const forebay_responses_stream_decode_argument *argument,
                                      forebay_responses_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 0, answer, refusal, "responses' stream_decode");
}

spisor_status responses_stream_decode_finish(void *context, const forebay_responses_stream_decode_argument *argument,
                                             forebay_responses_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 1, answer, refusal, "responses' stream_decode_finish");
}

RESPONSES_RELEASE_ANSWER(responses_release_events, forebay_responses_events_answer, EVENTS_ANSWER_SHAPE)

void responses_release_stream_decoder(void *context, forebay_responses_stream_decoder *decoder) {
    (void)context;
    if (decoder != NULL) {
        spisor_memory_release(decoder->pending.text.bytes);
        spisor_memory_release(decoder->state.blocks.entries);
        spisor_memory_release(decoder->state.closed.entries);
        spisor_memory_release(decoder->state.written.entries);
        spisor_memory_release(decoder->state.calls.entries);
        spisor_memory_release(decoder);
    }
}

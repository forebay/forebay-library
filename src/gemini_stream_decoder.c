#include <string.h>

#include "answer_storage.h"
#include "definition_support.h"
#include "gemini_operations.h"
#include "gemini_stream.h"
#include "spisor/allocation.h"
#include "wire_refusal.h"

#define DECODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_stream_decode_argument, length)
#define EVENTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_gemini_events_answer, storage)

spisor_status gemini_stream_decoder_open(void *context, forebay_gemini_stream_decoder **decoder,
                                         spisor_refusal *refusal) {
    (void)context;
    if (decoder == NULL || *decoder != NULL) {
        return spisor_refuse_shape(refusal, "gemini's stream_decoder_open");
    }
    forebay_gemini_stream_decoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *decoder = opened;
    return SPISOR_OK;
}

static void read_payload(event_feed *feed, const char *payload, size_t length) {
    gemini_decode_payload((gemini_decode_feed *)feed, payload, length);
}

static void read_end(event_feed *feed) {
    gemini_decode_end((gemini_decode_feed *)feed);
}

static void settle(forebay_gemini_stream_decoder *decoder, gemini_decode_feed *feed, int keep) {
    if (feed->state.usage != decoder->state.usage) {
        spisor_memory_release(keep ? decoder->state.usage : feed->state.usage);
    }
    if (feed->state.idless_calls != decoder->state.idless_calls) {
        spisor_memory_release(keep ? decoder->state.idless_calls : feed->state.idless_calls);
    }
    if (keep) {
        decoder->state = feed->state;
    }
}

/** Feeds a piece, then the end of the stream when `ends` is 1; the decoder changes only when the answer is OK. */
static spisor_status decode_piece(const forebay_gemini_stream_decode_argument *argument, int ends,
                                  forebay_gemini_events_answer *answer, spisor_refusal *refusal,
                                  const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, DECODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, EVENTS_ANSWER_SHAPE, answer->event_count)) {
        return spisor_refuse_shape(refusal, operation);
    }
    forebay_gemini_stream_decoder *decoder = argument->decoder;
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
    gemini_decode_feed feed;
    event_feed_begin(&feed.base, GEMINI_EXTENSION_EXTRA);
    feed.state = decoder->state;
    feed.held = &decoder->state;
    spisor_status status = event_feed_run(&feed.base, &scan, ends, read_payload, read_end, &answer->events,
                                          &answer->event_count, &answer->storage, refusal);
    if (status == SPISOR_OK) {
        sse_frames_commit(&decoder->pending, &scan);
    }
    settle(decoder, &feed, status == SPISOR_OK);
    return status;
}

spisor_status gemini_stream_decode(void *context, const forebay_gemini_stream_decode_argument *argument,
                                   forebay_gemini_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 0, answer, refusal, "gemini's stream_decode");
}

spisor_status gemini_stream_decode_finish(void *context, const forebay_gemini_stream_decode_argument *argument,
                                          forebay_gemini_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 1, answer, refusal, "gemini's stream_decode_finish");
}

GEMINI_RELEASE_ANSWER(gemini_release_events, forebay_gemini_events_answer, EVENTS_ANSWER_SHAPE)

void gemini_release_stream_decoder(void *context, forebay_gemini_stream_decoder *decoder) {
    (void)context;
    if (decoder != NULL) {
        spisor_memory_release(decoder->pending.text.bytes);
        spisor_memory_release(decoder->state.usage);
        spisor_memory_release(decoder->state.idless_calls);
        spisor_memory_release(decoder);
    }
}

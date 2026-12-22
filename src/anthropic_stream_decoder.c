#include <string.h>

#include "anthropic_decode.h"
#include "event_feed.h"
#include "sse_frames.h"
#include "anthropic_operations.h"
#include "definition_support.h"
#include "wire_read.h"
#include "spisor/allocation.h"
#include "naula/json.h"

#define DECODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_stream_decode_argument, length)
#define EVENTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_events_answer, storage)

#define ENDED_BEFORE_STOP "the stream ended before its message_stop"

/** What a stream has come to: `ended` by a `message_stop` or an error frame, `gave_reason` by a stop reason. */
typedef struct stream_progress {
    int ended;
    int gave_reason;
} stream_progress;

/** A stream being read: the SSE text not yet read, and what the frames read so far came to. */
struct forebay_anthropic_stream_decoder {
    sse_pending pending;
    stream_progress progress;
};

spisor_status anthropic_stream_decoder_open(void *context, forebay_anthropic_stream_decoder **decoder,
                                            spisor_refusal *refusal) {
    (void)context;
    if (decoder == NULL || *decoder != NULL) {
        return spisor_refuse_shape(refusal, "anthropic's stream_decoder_open");
    }
    forebay_anthropic_stream_decoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *decoder = opened;
    return SPISOR_OK;
}

/** How many frames the scan will complete, read from a copy, so the scan itself is left where it was. */
static size_t frame_count(const sse_frame_scan *scan) {
    sse_frame_scan copy = *scan;
    sse_frame frame;
    size_t count = 0;
    while (sse_frames_next(&copy, &frame)) {
        count++;
    }
    return count;
}

static void note_progress(stream_progress *progress, const forebay_ir_event *event, const cJSON *root) {
    progress->ended |= event->kind == FOREBAY_IR_EVENT_MESSAGE_STOP || event->kind == FOREBAY_IR_EVENT_ERROR;
    progress->gave_reason |= event->kind == FOREBAY_IR_EVENT_MESSAGE_DELTA &&
                             wire_string(wire_member(wire_member(root, "delta"), "stop_reason")) != NULL;
}

/**
 * The event of one frame into `*event`, noted in `progress`, 1 when it yields one.
 *
 * @implNote A frame cut short by a dropped connection is not JSON and yields nothing, as a frame of an unknown type
 * does; so does JSON with a NUL in a string, which this library cannot read.
 */
static int decode_frame(wire_reader *reader, const sse_frame_scan *scan, const sse_frame *frame,
                        stream_progress *progress, forebay_ir_event *event) {
    size_t length = 0;
    int out_of_memory = 0;
    char *payload = sse_frame_payload(scan, frame, &length, &out_of_memory);
    cJSON *root = NULL;
    const char *reason = NULL;
    if (payload != NULL) {
        out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)payload, length, &root, &reason) ==
                        NAULA_OUT_OF_MEMORY;
    }
    spisor_memory_release(payload);
    int decoded = root != NULL && anthropic_decode_stream_frame(reader, root, event);
    if (decoded) {
        note_progress(progress, event, root);
    }
    cJSON_Delete(root);
    reader->out_of_memory |= out_of_memory;
    return decoded;
}

/** The end of a stream nothing ended: the message's stop when it gave its reason to stop, else the error of a cut. */
static forebay_ir_event missing_end(const stream_progress *progress) {
    forebay_ir_event end = {0};
    end.kind = progress->gave_reason ? FOREBAY_IR_EVENT_MESSAGE_STOP : FOREBAY_IR_EVENT_ERROR;
    if (!progress->gave_reason) {
        end.error_type = EVENT_FEED_INVALID_STREAM;
        end.message = ENDED_BEFORE_STOP;
    }
    return end;
}

/**
 * The events of every frame the scan completes, into the reader's storage, then, when `last` is 1 and nothing has
 * ended the stream, its missing end. 0 once memory has run out.
 */
static int decode_frames(wire_reader *reader, sse_frame_scan *scan, int last, stream_progress *progress,
                         forebay_anthropic_events_answer *answer) {
    forebay_ir_event *events = wire_take(reader, frame_count(scan) + (size_t)last, sizeof *events);
    size_t count = 0;
    sse_frame frame;
    while (!reader->out_of_memory && sse_frames_next(scan, &frame)) {
        if (decode_frame(reader, scan, &frame, progress, &events[count])) {
            count++;
        } else {
            memset(&events[count], 0, sizeof events[count]);
        }
    }
    if (last && !progress->ended && !reader->out_of_memory) {
        events[count++] = missing_end(progress);
    }
    answer->events = count == 0 ? NULL : events;
    answer->event_count = count;
    return !reader->out_of_memory;
}

/** Feeds a piece, then the end of the stream when `ends` is 1; the decoder changes only when the answer is OK. */
static spisor_status decode_piece(const forebay_anthropic_stream_decode_argument *argument, int ends,
                                  forebay_anthropic_events_answer *answer, spisor_refusal *refusal,
                                  const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, DECODE_SHAPE) ||
        !SPISOR_IS_EMPTY_COUNTED_ANSWER(answer, EVENTS_ANSWER_SHAPE, answer->event_count)) {
        return spisor_refuse_shape(refusal, operation);
    }
    if (argument->decoder == NULL) {
        return forebay_refuse_member(refusal, "decoder", "a decoder stream_decoder_open answered");
    }
    if (argument->bytes == NULL && argument->length > 0) {
        return wire_refuse_bytes(refusal);
    }
    sse_frame_scan scan;
    if (!sse_frames_begin(&argument->decoder->pending, argument->bytes, argument->length, ends, &scan)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    void *storage = NULL;
    wire_reader reader = {&storage, 0, ANTHROPIC_EXTENSION_EXTRA};
    forebay_anthropic_events_answer decoded = {0};
    stream_progress progress = argument->decoder->progress;
    if (!decode_frames(&reader, &scan, ends, &progress, &decoded)) {
        forebay_storage_release(storage);
        return SPISOR_OUT_OF_MEMORY;
    }
    sse_frames_commit(&argument->decoder->pending, &scan);
    if (ends) {
        memset(&progress, 0, sizeof progress);
    }
    argument->decoder->progress = progress;
    answer->events = decoded.events;
    answer->event_count = decoded.event_count;
    answer->storage = storage;
    return SPISOR_OK;
}

spisor_status anthropic_stream_decode(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                      forebay_anthropic_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 0, answer, refusal, "anthropic's stream_decode");
}

spisor_status anthropic_stream_decode_finish(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                             forebay_anthropic_events_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return decode_piece(argument, 1, answer, refusal, "anthropic's stream_decode_finish");
}

ANTHROPIC_RELEASE_ANSWER(anthropic_release_events, forebay_anthropic_events_answer, EVENTS_ANSWER_SHAPE)

void anthropic_release_stream_decoder(void *context, forebay_anthropic_stream_decoder *decoder) {
    (void)context;
    if (decoder != NULL) {
        spisor_memory_release(decoder->pending.text.bytes);
        spisor_memory_release(decoder);
    }
}

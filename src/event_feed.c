#include "event_feed.h"

#include <string.h>

#include "answer_storage.h"
#include "spisor/allocation.h"

void event_feed_begin(event_feed *feed, const char *extra_key) {
    feed->storage = NULL;
    feed->reader.storage = &feed->storage;
    feed->reader.out_of_memory = 0;
    feed->reader.extra_key = extra_key;
    feed->events = (byte_buffer){NULL, 0, 0};
    feed->refused = NULL;
}

forebay_ir_event *event_feed_add(event_feed *feed, uint32_t kind) {
    forebay_ir_event event;
    memset(&event, 0, sizeof event);
    event.kind = kind;
    if (feed->reader.out_of_memory || !byte_buffer_append(&feed->events, &event, sizeof event)) {
        feed->reader.out_of_memory = 1;
        return NULL;
    }
    return (forebay_ir_event *)(feed->events.bytes + feed->events.length - sizeof event);
}

void event_feed_add_error(event_feed *feed, const char *type, const char *message) {
    forebay_ir_event *event = event_feed_add(feed, FOREBAY_IR_EVENT_ERROR);
    if (event != NULL) {
        event->error_type = type;
        event->message = message;
    }
}

/** The payload of one frame read by `payload`; 0 once memory has run out. */
static int read_frame(event_feed *feed, const sse_frame_scan *scan, const sse_frame *frame,
                      event_feed_payload payload) {
    size_t length = 0;
    int out_of_memory = 0;
    char *text = sse_frame_payload(scan, frame, &length, &out_of_memory);
    feed->reader.out_of_memory |= out_of_memory;
    if (text != NULL) {
        payload(feed, text, length);
    }
    spisor_memory_release(text);
    return !feed->reader.out_of_memory;
}

/** The feed's events as an array in its storage; 0 when memory runs out. */
static int take_events(event_feed *feed, const forebay_ir_event **events, size_t *count) {
    size_t total = feed->events.length / sizeof(forebay_ir_event);
    forebay_ir_event *taken = wire_take(&feed->reader, total, sizeof *taken);
    if (total > 0 && taken == NULL) {
        return 0;
    }
    if (total > 0) {
        memcpy(taken, feed->events.bytes, feed->events.length);
    }
    *events = taken;
    *count = total;
    return 1;
}

spisor_status event_feed_run(event_feed *feed, sse_frame_scan *scan, int ends, event_feed_payload payload,
                             event_feed_end end, const forebay_ir_event **events, size_t *count, void **storage,
                             spisor_refusal *refusal) {
    sse_frame frame;
    int read = 1;
    while (read && feed->refused == NULL && sse_frames_next(scan, &frame)) {
        read = read_frame(feed, scan, &frame, payload);
    }
    if (read && feed->refused == NULL && ends) {
        end(feed);
        read = !feed->reader.out_of_memory;
    }
    int answered = read && feed->refused == NULL && take_events(feed, events, count);
    spisor_memory_release(feed->events.bytes);
    feed->events = (byte_buffer){NULL, 0, 0};
    if (answered) {
        *storage = feed->storage;
        return SPISOR_OK;
    }
    forebay_storage_release(feed->storage);
    feed->storage = NULL;
    return read && feed->refused != NULL ? wire_refuse_reason(refusal, feed->refused) : SPISOR_OUT_OF_MEMORY;
}

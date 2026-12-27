#include <string.h>

#include "byte_buffer.h"
#include "anthropic_encode.h"
#include "anthropic_marks.h"
#include "anthropic_operations.h"
#include "anthropic_unsigned.h"
#include "ir_check.h"
#include "definition_support.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"
#include "wire_body.h"

#define ENCODE_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_stream_encode_argument, event_count)
#define SHARES_SHAPE SPISOR_SHAPE_THROUGH(forebay_anthropic_stream_encode_argument, shares_conversation)
#define STREAM_STATUS 200u

/** A stream being written, which keeps between events what of its thinking has no signature yet. */
struct forebay_anthropic_stream_encoder {
    anthropic_unsigned blocks;
};

spisor_status anthropic_stream_encoder_open(void *context, forebay_anthropic_stream_encoder **encoder,
                                            spisor_refusal *refusal) {
    (void)context;
    if (encoder == NULL || *encoder != NULL) {
        return spisor_refuse_shape(refusal, "anthropic's stream_encoder_open");
    }
    forebay_anthropic_stream_encoder *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *encoder = opened;
    return SPISOR_OK;
}

static int append_text(byte_buffer *text, const char *bytes) {
    return byte_buffer_append(text, bytes, strlen(bytes));
}

/** Appends one event's frame: `event:` naming the data's type, `data:` holding its JSON, and a blank line. */
static int append_frame(byte_buffer *text, const cJSON *data) {
    char *json = spisor_json_stringify(data);
    int appended = json != NULL && append_text(text, "event: ") &&
                   append_text(text, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, "type"))) &&
                   append_text(text, "\ndata: ") && append_text(text, json) && append_text(text, "\n\n");
    spisor_memory_release(json);
    return appended;
}

static int is_shared_stream(const forebay_anthropic_stream_encode_argument *argument) {
    return spisor_has_shape(argument->size, SHARES_SHAPE) && argument->shares_conversation;
}

/** Appends the frame that signs the block with our mark alone; 0 when memory runs out. */
static int append_mark(byte_buffer *text, uint64_t block) {
    wire_writer writer = {SPISOR_OK, NULL};
    forebay_ir_event signature = {0};
    signature.kind = FOREBAY_IR_EVENT_THINKING_SIGNATURE;
    signature.index = block;
    signature.signature = ANTHROPIC_SIGNATURE_MARK;
    cJSON *data = anthropic_encode_stream_event(&writer, &signature);
    int appended = writer.status == SPISOR_OK && append_frame(text, data);
    cJSON_Delete(data);
    return appended;
}

/** Writes every event's frame into `text`; OK, MALFORMED with the writer's problem, or OUT_OF_MEMORY. */
static spisor_status write_frames(const forebay_anthropic_stream_encode_argument *argument, anthropic_unsigned *blocks,
                                  byte_buffer *text, ir_problem *problem) {
    int is_shared = is_shared_stream(argument);
    for (size_t index = 0; index < argument->event_count; index++) {
        if (!ir_is_known_event(&argument->events[index])) {
            continue;
        }
        int is_due = is_shared && anthropic_unsigned_mark_is_due(blocks, &argument->events[index]);
        if (is_due && argument->events[index].kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP &&
            !append_mark(text, argument->events[index].index)) {
            return SPISOR_OUT_OF_MEMORY;
        }
        wire_writer writer = {SPISOR_OK, NULL};
        cJSON *data = anthropic_encode_stream_event(&writer, &argument->events[index]);
        int appended = writer.status == SPISOR_OK && (!is_shared || anthropic_mark_frame(data, is_due)) && append_frame(text, data);
        cJSON_Delete(data);
        if (writer.status == SPISOR_MALFORMED) {
            wire_writer_problem(&writer, problem);
            return SPISOR_MALFORMED;
        }
        if (!appended) {
            return SPISOR_OUT_OF_MEMORY;
        }
    }
    return SPISOR_OK;
}

/** Fills the answer with a copy of the text, "" for none; 0 when memory runs out, the answer left empty. */
static int fill_body(const byte_buffer *text, forebay_anthropic_body_answer *answer) {
    wire_text copy = {NULL, 0, NULL};
    if (!wire_text_copy(text->bytes, text->length, &copy)) {
        return 0;
    }
    answer->bytes = copy.bytes;
    answer->length = copy.length;
    answer->storage = copy.storage;
    return 1;
}

/** Keeps what the call noted of the stream's blocks once its text is handed out, so one that failed changes nothing. */
static void settle_blocks(forebay_anthropic_stream_encoder *encoder, anthropic_unsigned *noted, int is_kept) {
    if (is_kept) {
        spisor_memory_release(encoder->blocks.indexes);
        encoder->blocks = *noted;
    } else {
        spisor_memory_release(noted->indexes);
    }
}

static spisor_status encode_events(const forebay_anthropic_stream_encode_argument *argument,
                                   forebay_anthropic_body_answer *answer, spisor_refusal *refusal,
                                   const char *operation) {
    if (argument == NULL || !spisor_has_shape(argument->size, ENCODE_SHAPE) ||
        !anthropic_body_answer_is_empty(answer)) {
        return spisor_refuse_shape(refusal, operation);
    }
    if (argument->encoder == NULL) {
        return forebay_refuse_member(refusal, "encoder", "an encoder stream_encoder_open answered");
    }
    ir_problem problem;
    spisor_status status = ir_check_events(argument->events, argument->event_count, &problem);
    byte_buffer text = {NULL, 0, 0};
    anthropic_unsigned blocks = {NULL, 0};
    if (status == SPISOR_OK && is_shared_stream(argument) &&
        !anthropic_unsigned_copy(&argument->encoder->blocks, argument->event_count, &blocks)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status == SPISOR_OK) {
        status = write_frames(argument, &blocks, &text, &problem);
    }
    if (status == SPISOR_OK && !fill_body(&text, answer)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status == SPISOR_OK) {
        anthropic_head_body(answer, STREAM_STATUS, ANTHROPIC_EVENT_STREAM);
    }
    settle_blocks(argument->encoder, &blocks, status == SPISOR_OK && is_shared_stream(argument));
    spisor_memory_release(text.bytes);
    return status == SPISOR_MALFORMED ? ir_refuse_problem(refusal, &problem) : status;
}

spisor_status anthropic_stream_encode(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                      forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "anthropic's stream_encode");
}

spisor_status anthropic_stream_encode_finish(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                             forebay_anthropic_body_answer *answer, spisor_refusal *refusal) {
    (void)context;
    return encode_events(argument, answer, refusal, "anthropic's stream_encode_finish");
}

void anthropic_release_stream_encoder(void *context, forebay_anthropic_stream_encoder *encoder) {
    (void)context;
    if (encoder != NULL) {
        spisor_memory_release(encoder->blocks.indexes);
    }
    spisor_memory_release(encoder);
}

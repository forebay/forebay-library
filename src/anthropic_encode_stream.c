#include "anthropic_encode.h"
#include "anthropic_stop_reason.h"

/** A new object whose `type` is `type`. */
static cJSON *typed_object(wire_writer *writer, const char *type) {
    cJSON *object = wire_new_object(writer);
    wire_set_text(writer, object, "type", type);
    return object;
}

/** Usage as the wire writes it, or the counts the translator writes for none: `default_input` adds input tokens. */
static cJSON *usage_or_default(wire_writer *writer, const forebay_ir_usage *usage, int default_input) {
    if (usage != NULL) {
        return anthropic_encode_usage(writer, usage);
    }
    cJSON *wire = wire_new_object(writer);
    if (default_input) {
        wire_set_count(writer, wire, "input_tokens", 0);
    }
    wire_set_count(writer, wire, "output_tokens", 0);
    return wire;
}

static cJSON *encode_message_start(wire_writer *writer, const forebay_ir_event *event) {
    cJSON *message = wire_new_object(writer);
    wire_set_text_or_null(writer, message, "id", event->id);
    wire_set_text(writer, message, "type", "message");
    wire_set_text_or_null(writer, message, "role", event->role);
    wire_set(writer, message, "content", wire_new_array(writer));
    wire_set_text_or_null(writer, message, "model", event->model);
    wire_set_text_or_null(writer, message, "stop_reason", NULL);
    wire_set_text_or_null(writer, message, "stop_sequence", NULL);
    wire_set(writer, message, "usage", usage_or_default(writer, event->usage, 1));
    wire_set_extensions(writer, message, event->extensions, ANTHROPIC_EXTENSION_EXTRA);
    cJSON *data = typed_object(writer, "message_start");
    wire_set(writer, data, "message", message);
    return data;
}

/** The wire block of a block that arrived whole, as a message's content writes it. */
static cJSON *whole_block_of(wire_writer *writer, const forebay_ir_block *block) {
    cJSON *list = anthropic_encode_block_list(writer, block, 1);
    cJSON *item = list == NULL ? NULL : cJSON_DetachItemFromArray(list, 0);
    cJSON_Delete(list);
    if (item == NULL && writer->status == SPISOR_OK) {
        writer->status = SPISOR_OUT_OF_MEMORY;
    }
    return item;
}

static cJSON *content_block_of(wire_writer *writer, const forebay_ir_event *event) {
    if (event->block_kind == FOREBAY_IR_BLOCK_IMAGE || event->block_kind == FOREBAY_IR_BLOCK_UNKNOWN) {
        return whole_block_of(writer, event->block);
    }
    if (event->block_kind == FOREBAY_IR_BLOCK_TOOL_USE) {
        cJSON *block = typed_object(writer, "tool_use");
        wire_set_text_or_null(writer, block, "id", event->tool_use_id);
        wire_set_text_or_null(writer, block, "name", event->tool_name);
        wire_set(writer, block, "input", wire_new_object(writer));
        return block;
    }
    int thinking = event->block_kind == FOREBAY_IR_BLOCK_THINKING;
    cJSON *block = typed_object(writer, thinking ? "thinking" : "text");
    wire_set_text(writer, block, thinking ? "thinking" : "text", "");
    return block;
}

/** A frame of `type` carrying the event's `index`. */
static cJSON *indexed_frame(wire_writer *writer, const char *type, const forebay_ir_event *event) {
    cJSON *data = typed_object(writer, type);
    wire_set_count(writer, data, "index", event->index);
    return data;
}

static cJSON *encode_content_block_start(wire_writer *writer, const forebay_ir_event *event) {
    cJSON *data = indexed_frame(writer, "content_block_start", event);
    wire_set(writer, data, "content_block", content_block_of(writer, event));
    return data;
}

/** A content block delta of `type` whose `member` holds `text`, null for none. */
static cJSON *encode_delta(wire_writer *writer, const forebay_ir_event *event, const char *type,
                           const char *member, const char *text) {
    cJSON *delta = typed_object(writer, type);
    wire_set_text_or_null(writer, delta, member, text);
    cJSON *data = indexed_frame(writer, "content_block_delta", event);
    wire_set(writer, data, "delta", delta);
    return data;
}

static cJSON *encode_message_delta(wire_writer *writer, const forebay_ir_event *event) {
    const spisor_value *stop_sequence =
        wire_extension_of(event->extensions, ANTHROPIC_EXTENSION_STOP_SEQUENCE_RAW);
    cJSON *delta = wire_new_object(writer);
    wire_set_text_or_null(writer, delta, "stop_reason",
                          event->stop_reason == NULL ? NULL : anthropic_stop_reason_to_wire(event->stop_reason));
    if (stop_sequence == NULL) {
        wire_set_text_or_null(writer, delta, "stop_sequence", NULL);
    } else {
        wire_set_value(writer, delta, "stop_sequence", stop_sequence, ANTHROPIC_EXTENSION_STOP_SEQUENCE_RAW);
    }
    wire_set_extensions(writer, delta, event->extensions, ANTHROPIC_EXTENSION_EXTRA);
    cJSON *data = typed_object(writer, "message_delta");
    wire_set(writer, data, "delta", delta);
    wire_set(writer, data, "usage", usage_or_default(writer, event->usage, 0));
    return data;
}

static cJSON *encode_error(wire_writer *writer, const forebay_ir_event *event) {
    cJSON *error = wire_new_object(writer);
    wire_set_text_or_null(writer, error, "type", event->error_type);
    wire_set_text_or_null(writer, error, "message", event->message);
    cJSON *data = typed_object(writer, "error");
    wire_set(writer, data, "error", error);
    return data;
}

cJSON *anthropic_encode_stream_event(wire_writer *writer, const forebay_ir_event *event) {
    switch (event->kind) {
    case FOREBAY_IR_EVENT_MESSAGE_START:
        return encode_message_start(writer, event);
    case FOREBAY_IR_EVENT_CONTENT_BLOCK_START:
        return encode_content_block_start(writer, event);
    case FOREBAY_IR_EVENT_TEXT_DELTA:
        return encode_delta(writer, event, "text_delta", "text", event->text);
    case FOREBAY_IR_EVENT_THINKING_DELTA:
        return encode_delta(writer, event, "thinking_delta", "thinking", event->text);
    case FOREBAY_IR_EVENT_THINKING_SIGNATURE:
        return encode_delta(writer, event, "signature_delta", "signature", event->signature);
    case FOREBAY_IR_EVENT_TOOL_INPUT_DELTA:
        return encode_delta(writer, event, "input_json_delta", "partial_json", event->partial_json);
    case FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP:
        return indexed_frame(writer, "content_block_stop", event);
    case FOREBAY_IR_EVENT_MESSAGE_DELTA:
        return encode_message_delta(writer, event);
    case FOREBAY_IR_EVENT_MESSAGE_STOP:
        return typed_object(writer, "message_stop");
    default:
        return encode_error(writer, event);
    }
}

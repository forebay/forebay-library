#include "openai_codec.h"

/** What the response recorded under `key` when it was read, NULL for none or JSON null. */
static const spisor_value *recorded_raw(const forebay_ir_response *response, const char *key) {
    const spisor_value *raw = wire_extension_of(response->extensions, key);
    return raw == NULL || raw->kind == SPISOR_VALUE_NULL ? NULL : raw;
}

static cJSON *encode_message(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *message = wire_new_object(writer);
    const spisor_value *role = recorded_raw(response, OPENAI_EXTENSION_MESSAGE_ROLE_RAW);
    if (role == NULL) {
        wire_set_text(writer, message, "role", "assistant");
    } else {
        wire_set_value(writer, message, "role", role, OPENAI_EXTENSION_MESSAGE_ROLE_RAW);
    }
    openai_set_assistant_members(
        writer, message, response->content, response->content_count,
        wire_extension_flag_is_set(response->extensions, OPENAI_EXTENSION_CONTENT_IS_PARTS) ? OPENAI_STRING_NEVER
                                                                                            : OPENAI_STRING_ALL_PLAIN,
        openai_empty_content_of(response->extensions, OPENAI_EMPTY_AS_NULL));
    wire_set_record(writer, message, recorded_raw(response, OPENAI_EXTENSION_MESSAGE_EXTRA_RAW),
                    OPENAI_EXTENSION_MESSAGE_EXTRA_RAW);
    return message;
}

static cJSON *encode_first_choice(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *choice = wire_new_object(writer);
    const spisor_value *index = recorded_raw(response, OPENAI_EXTENSION_CHOICE_INDEX_RAW);
    if (index == NULL) {
        wire_set_count(writer, choice, "index", 0);
    } else {
        wire_set_value(writer, choice, "index", index, OPENAI_EXTENSION_CHOICE_INDEX_RAW);
    }
    const spisor_value *finish_reason = recorded_raw(response, OPENAI_EXTENSION_FINISH_REASON_RAW);
    if (finish_reason == NULL) {
        wire_set_text(writer, choice, "finish_reason", openai_stop_reason_to_wire(response->stop_reason));
    } else {
        wire_set_value(writer, choice, "finish_reason", finish_reason, OPENAI_EXTENSION_FINISH_REASON_RAW);
    }
    wire_set(writer, choice, "message", encode_message(writer, response));
    wire_set_record(writer, choice, recorded_raw(response, OPENAI_EXTENSION_CHOICE_EXTRA_RAW),
                    OPENAI_EXTENSION_CHOICE_EXTRA_RAW);
    return choice;
}

static cJSON *encode_choices(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *choices = wire_new_array(writer);
    wire_append(writer, choices, encode_first_choice(writer, response));
    const spisor_value *extra =
        wire_value_of_kind(recorded_raw(response, OPENAI_EXTENSION_EXTRA_CHOICES_RAW), SPISOR_VALUE_LIST);
    for (size_t index = 0; extra != NULL && index < extra->count; index++) {
        wire_append(writer, choices, wire_json_of(writer, &extra->items[index], OPENAI_EXTENSION_EXTRA_CHOICES_RAW));
    }
    return choices;
}

cJSON *openai_encode_response_object(wire_writer *writer, const forebay_ir_response *response) {
    cJSON *wire = wire_new_object(writer);
    wire_set_text(writer, wire, "id", response->id);
    wire_set_text(writer, wire, "model", response->model);
    wire_set(writer, wire, "choices", encode_choices(writer, response));
    if (response->usage != NULL) {
        wire_set(writer, wire, "usage", openai_encode_usage(writer, response->usage));
    }
    wire_set_extensions(writer, wire, response->extensions, OPENAI_EXTENSION_EXTRA);
    return wire;
}

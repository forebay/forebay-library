#include <string.h>

#include "openai_codec.h"
#include "stop_reason_map.h"
#include "wire_read.h"

/**
 * $choiceIndexRaw, $finishReasonRaw, $messageRoleRaw, $contentIsString or $contentIsAbsent, $messageExtraRaw,
 * $choiceExtraRaw and $extraChoicesRaw.
 */
#define RESPONSE_TRANSLATOR_KEYS 7

static const char *const RESPONSE_CONSUMED[] = {"id", "model", "choices", "usage"};
static const char *const CHOICE_CONSUMED[] = {"index", "finish_reason", "message"};
static const char *const MESSAGE_CONSUMED[] = {"role", "content", "tool_calls", "reasoning_content"};

/** Puts the members of `wire` no key of `consumed` names under `key`, as one record, when there is any. */
static void put_leftovers(wire_reader *reader, wire_extension_list *extensions, const char *key, const cJSON *wire,
                          const char *const *consumed, size_t consumed_count) {
    const spisor_value *record = wire_record_of_unconsumed(reader, wire, consumed, consumed_count);
    if (record != NULL) {
        wire_extensions_put_value(reader, extensions, key, record);
    }
}

/** Whether an answer that finished for `reason` may end in the middle of what the model wrote. */
static int is_cut_for(const char *reason) {
    return reason != NULL && (strcmp(reason, "length") == 0 || strcmp(reason, "content_filter") == 0);
}

static void decode_message(body_reading *reading, const cJSON *message, int is_cut, forebay_ir_response *response,
                           wire_extension_list *extensions) {
    wire_reader *reader = &reading->reader;
    wire_extensions_put_json(reader, extensions, OPENAI_EXTENSION_MESSAGE_ROLE_RAW, wire_member(message, "role"));
    openai_content_shape shape =
        openai_decode_message_blocks(reading, message, is_cut, &response->content, &response->content_count);
    if (shape == OPENAI_CONTENT_PARTS && cJSON_IsArray(wire_member(message, "content"))) {
        wire_extensions_put_flag(reader, extensions, OPENAI_EXTENSION_CONTENT_IS_PARTS);
    } else if (shape == OPENAI_CONTENT_ABSENT) {
        wire_extensions_put_flag(reader, extensions, OPENAI_EXTENSION_CONTENT_IS_ABSENT);
    }
    put_leftovers(reader, extensions, OPENAI_EXTENSION_MESSAGE_EXTRA_RAW, message, WIRE_KEYS_OF(MESSAGE_CONSUMED));
}

static void decode_choice(body_reading *reading, const cJSON *choice, forebay_ir_response *response,
                          wire_extension_list *extensions) {
    wire_reader *reader = &reading->reader;
    const cJSON *finish_reason = wire_member(choice, "finish_reason");
    const char *finish_text = wire_string(finish_reason);
    wire_extensions_put_json(reader, extensions, OPENAI_EXTENSION_CHOICE_INDEX_RAW, wire_member(choice, "index"));
    response->stop_reason = openai_stop_reason_to_ir(finish_text);
    wire_extensions_put_json(reader, extensions, OPENAI_EXTENSION_FINISH_REASON_RAW,
                             finish_text == NULL ? NULL : finish_reason);
    const cJSON *message = wire_map(wire_member(choice, "message"));
    if (message != NULL) {
        decode_message(reading, message, is_cut_for(finish_text), response, extensions);
    }
    put_leftovers(reader, extensions, OPENAI_EXTENSION_CHOICE_EXTRA_RAW, choice, WIRE_KEYS_OF(CHOICE_CONSUMED));
}

/** Every choice after the first, kept whole as a list; nothing for one choice or none. */
static void put_extra_choices(wire_reader *reader, const cJSON *choices, wire_extension_list *extensions) {
    if (cJSON_GetArraySize(choices) < 2) {
        return;
    }
    const spisor_value *all = wire_copy_value(reader, choices);
    if (all == NULL || all->kind != SPISOR_VALUE_LIST) {
        return;
    }
    spisor_value rest = *all;
    rest.items = all->items + 1;
    rest.count = all->count - 1;
    wire_extensions_put_value(reader, extensions, OPENAI_EXTENSION_EXTRA_CHOICES_RAW, &rest);
}

static void decode_members(body_reading *reading, const cJSON *root, forebay_ir_response *response) {
    wire_reader *reader = &reading->reader;
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, RESPONSE_TRANSLATOR_KEYS, (size_t)cJSON_GetArraySize(root));
    response->id = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "id")));
    response->model = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "model")));
    response->usage = openai_decode_usage(reader, wire_member(root, "usage"), &reading->refused);
    const cJSON *choices = wire_list(wire_member(root, "choices"));
    const cJSON *first = wire_map(cJSON_GetArrayItem(choices, 0));
    if (first != NULL) {
        decode_choice(reading, first, response, &extensions);
    }
    put_extra_choices(reader, choices, &extensions);
    wire_extensions_put_unconsumed(reader, &extensions, root, WIRE_KEYS_OF(RESPONSE_CONSUMED));
    response->extensions = wire_extensions_finish(reader, &extensions);
}

const forebay_ir_response *openai_decode_response(body_reading *reading, const cJSON *root) {
    forebay_ir_response *response = wire_take(&reading->reader, 1, sizeof *response);
    if (response == NULL) {
        return NULL;
    }
    response->size = (uint32_t)sizeof *response;
    response->id = "";
    response->model = "";
    response->stop_reason = STOP_REASON_UNMAPPED;
    if (wire_map(root) != NULL) {
        decode_members(reading, root, response);
    }
    return reading->reader.out_of_memory ? NULL : response;
}

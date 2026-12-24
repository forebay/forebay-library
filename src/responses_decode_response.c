#include <string.h>

#include "naula/json.h"
#include "responses_codec.h"
#include "stop_reason_map.h"
#include "wire_read.h"

/** The blocks being filled, NULL while they are only counted. */
typedef struct block_list {
    forebay_ir_block *blocks;
    size_t count;
    int calls_a_tool;
    /** Whether the answer was cut off, so that its last call may lack the end of its arguments. */
    int is_cut;
} block_list;

/** The next block, zeroed but its kind; NULL while blocks are only counted. */
static forebay_ir_block *next_block(block_list *list, uint32_t kind) {
    forebay_ir_block *block = list->blocks == NULL ? NULL : &list->blocks[list->count];
    list->count++;
    if (block != NULL) {
        block->kind = kind;
    }
    return block;
}

static void read_reasoning(wire_reader *reader, const cJSON *item, const char *origin, block_list *list) {
    forebay_ir_block *block = next_block(list, FOREBAY_IR_BLOCK_THINKING);
    if (block != NULL) {
        block->text = responses_reasoning_text(reader, item);
        block->signature = responses_reasoning_note(reader, item, origin);
    }
}

static void read_message(wire_reader *reader, const cJSON *item, const char *origin, block_list *list) {
    if (origin != NULL && wire_string(wire_member(item, "phase")) != NULL &&
        wire_string(wire_member(item, "id")) != NULL) {
        forebay_ir_block *note = next_block(list, FOREBAY_IR_BLOCK_THINKING);
        if (note != NULL) {
            note->text = "";
            note->signature = responses_message_note(reader, item, origin);
        }
    }
    const cJSON *part = NULL;
    cJSON_ArrayForEach(part, wire_list(wire_member(item, "content"))) {
        const char *text = responses_part_text(part);
        forebay_ir_block *block = text == NULL ? NULL : next_block(list, FOREBAY_IR_BLOCK_TEXT);
        if (block != NULL) {
            block->text = wire_copy_text(reader, text);
        }
    }
}

static int is_json(body_reading *reading, const char *text) {
    cJSON *parsed = NULL;
    const char *reason = NULL;
    reading->reader.out_of_memory |= naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &parsed,
                                                                         &reason) == NAULA_OUT_OF_MEMORY;
    int is_whole = parsed != NULL;
    cJSON_Delete(parsed);
    return is_whole;
}

/**
 * Whether a call of an answer that was cut off is not whole: by its own status, or because its arguments do not end, "" of
 * a call without a status among them, which may be one cut before its first.
 */
static int is_cut_call(body_reading *reading, const cJSON *item) {
    const char *arguments = wire_string_or_empty(wire_member(item, "arguments"));
    const char *status = wire_string(wire_member(item, "status"));
    if (status != NULL && strcmp(status, "completed") != 0) {
        return 1;
    }
    return arguments[0] == '\0' ? status == NULL : !is_json(reading, arguments);
}

/** @implNote A call that is not whole is left out: nobody can run it, and the answer's end says it was cut. */
static void read_call(body_reading *reading, const cJSON *item, block_list *list) {
    wire_reader *reader = &reading->reader;
    if (list->is_cut && is_cut_call(reading, item)) {
        return;
    }
    forebay_ir_block *block = next_block(list, FOREBAY_IR_BLOCK_TOOL_USE);
    list->calls_a_tool = 1;
    if (block != NULL) {
        block->id = wire_copy_text(reader, wire_string_or_empty(wire_member(item, "call_id")));
        block->name = wire_copy_text(reader, wire_string_or_empty(wire_member(item, "name")));
        block->input = body_read_arguments(reading, wire_string_or_empty(wire_member(item, "arguments")),
                                           responses_unreadable_arguments());
    }
}

static void read_items(body_reading *reading, const cJSON *output, block_list *list) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, output) {
        if (responses_is_type(item, "reasoning")) {
            read_reasoning(&reading->reader, item, reading->origin, list);
        } else if (responses_is_type(item, "message")) {
            read_message(&reading->reader, item, reading->origin, list);
        } else if (responses_is_type(item, "function_call")) {
            read_call(reading, item, list);
        }
    }
}

const forebay_ir_response *responses_decode_response(body_reading *reading, const cJSON *root) {
    wire_reader *reader = &reading->reader;
    forebay_ir_response *response = wire_take(reader, 1, sizeof *response);
    if (response == NULL) {
        return NULL;
    }
    const cJSON *output = wire_list(wire_member(root, "output"));
    const char *status = wire_string(wire_member(root, "status"));
    block_list list = {NULL, 0, 0, status != NULL && strcmp(status, "incomplete") == 0};
    read_items(reading, output, &list);
    list.blocks = wire_take(reader, list.count, sizeof *list.blocks);
    response->size = (uint32_t)sizeof *response;
    response->content = list.blocks;
    response->content_count = list.blocks == NULL ? 0 : list.count;
    if (list.blocks != NULL) {
        list.count = 0;
        read_items(reading, output, &list);
    }
    response->id = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "id")));
    response->model = wire_copy_text(reader, wire_string_or_empty(wire_member(root, "model")));
    response->stop_reason =
        wire_map(root) == NULL ? STOP_REASON_UNMAPPED : responses_stop_reason_of(root, list.calls_a_tool);
    response->usage = responses_decode_usage(reader, wire_member(root, "usage"), &reading->refused);
    return reader->out_of_memory ? NULL : response;
}

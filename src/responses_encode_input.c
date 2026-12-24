#include <stdio.h>
#include <string.h>

#include "data_url.h"
#include "responses_codec.h"
#include "spisor/allocation.h"
#include "spisor/json_write.h"

static int is_role(const forebay_ir_message *message, const char *role) {
    return strcmp(message->role, role) == 0;
}

static cJSON *typed(wire_writer *writer, const char *type) {
    cJSON *object = wire_new_object(writer);
    wire_set_text(writer, object, "type", type);
    return object;
}

static cJSON *input_text(wire_writer *writer, const char *text) {
    cJSON *part = typed(writer, "input_text");
    wire_set_text(writer, part, "text", text);
    return part;
}

static cJSON *input_image(wire_writer *writer, const forebay_ir_block *image) {
    cJSON *part = typed(writer, "input_image");
    if (image->data != NULL) {
        char *url = data_url_join(image->media_type, image->data);
        wire_set(writer, part, "image_url", url == NULL ? NULL : cJSON_CreateString(url));
        spisor_memory_release(url);
    } else {
        wire_set_text(writer, part, "image_url", image->url);
    }
    wire_set_text(writer, part, "detail", "auto");
    return part;
}

/** Names a block the format has no part for, an unknown one by the type its vendor gives it. */
static void leave_out(responses_asking *asking, const forebay_ir_block *block) {
    if (block->kind == FOREBAY_IR_BLOCK_UNKNOWN) {
        const spisor_value *type = wire_value_of_kind(wire_extension_of(block->raw, "type"), SPISOR_VALUE_TEXT);
        left_out_add(&asking->left, "content of type ", type == NULL ? "unknown" : type->text);
    } else if (block->kind == FOREBAY_IR_BLOCK_IMAGE) {
        left_out_add(&asking->left, "", "an image that is neither in the request nor at an address");
    } else if (block->kind == FOREBAY_IR_BLOCK_THINKING) {
        left_out_add(&asking->left, "", LEFT_OUT_THINKING);
    }
}

#define NOT_SENT_BEFORE "[Something of type "
#define NOT_SENT_AFTER " stood here. It was left out, since it cannot be sent to this model.]"

/** The name a tool search found, NULL for a block that is no such result and for a tool the request does not send. */
static const char *found_tool_of(const responses_asking *asking, const forebay_ir_block *block) {
    const spisor_value *raw = block->kind == FOREBAY_IR_BLOCK_UNKNOWN ? block->raw : NULL;
    const spisor_value *type = wire_value_of_kind(wire_extension_of(raw, "type"), SPISOR_VALUE_TEXT);
    const spisor_value *name = wire_value_of_kind(wire_extension_of(raw, "tool_name"), SPISOR_VALUE_TEXT);
    for (size_t index = 0; type != NULL && name != NULL && strcmp(type->text, "tool_reference") == 0 &&
                           index < asking->tool_count; index++) {
        if (strcmp(asking->tools[index].name, name->text) == 0) {
            return name->text;
        }
    }
    return NULL;
}

/** An input text of `before`, `name` and `after`. */
static cJSON *text_about(responses_asking *asking, const char *before, const char *name, const char *after) {
    size_t length = strlen(before) + strlen(name) + strlen(after) + 1;
    char *text = spisor_memory_allocate(length);
    cJSON *part = typed(asking->writer, "input_text");
    if (text != NULL) {
        snprintf(text, length, "%s%s%s", before, name, after);
    }
    wire_set(asking->writer, part, "text", text == NULL ? NULL : cJSON_CreateString(text));
    spisor_memory_release(text);
    return part;
}

/** A text that tells the model of a block it is not sent, so it does not take what is there for the whole. */
static cJSON *told_of(responses_asking *asking, const forebay_ir_block *block) {
    const spisor_value *type = block->kind == FOREBAY_IR_BLOCK_IMAGE
                                   ? NULL
                                   : wire_value_of_kind(wire_extension_of(block->raw, "type"), SPISOR_VALUE_TEXT);
    const char *name = type != NULL ? type->text : block->kind == FOREBAY_IR_BLOCK_IMAGE ? "image" : "unknown";
    return text_about(asking, NOT_SENT_BEFORE, name, NOT_SENT_AFTER);
}

/** Appends a block as an input part, or names it as left out, a text telling the model of it in its place. */
static void append_part(responses_asking *asking, cJSON *parts, const forebay_ir_block *block) {
    if (block->kind == FOREBAY_IR_BLOCK_TEXT) {
        wire_append(asking->writer, parts, input_text(asking->writer, block->text));
    } else if (block->kind == FOREBAY_IR_BLOCK_IMAGE && (block->data != NULL || block->url != NULL)) {
        wire_append(asking->writer, parts, input_image(asking->writer, block));
    } else if (found_tool_of(asking, block) != NULL) {
        wire_append(asking->writer, parts,
                    text_about(asking, "The tool \"", found_tool_of(asking, block), "\" is available."));
    } else {
        leave_out(asking, block);
        if (block->kind != FOREBAY_IR_BLOCK_THINKING) {
            wire_append(asking->writer, parts, told_of(asking, block));
        }
    }
}

/** Appends a message of `role` holding the blocks' parts, none for blocks that have no part. */
static void append_message(responses_asking *asking, cJSON *input, const char *role, const forebay_ir_block *blocks,
                           size_t count) {
    cJSON *parts = wire_new_array(asking->writer);
    for (size_t index = 0; index < count; index++) {
        append_part(asking, parts, &blocks[index]);
    }
    if (cJSON_GetArraySize(parts) == 0) {
        cJSON_Delete(parts);
        return;
    }
    cJSON *message = typed(asking->writer, "message");
    wire_set_text(asking->writer, message, "role", role);
    wire_set(asking->writer, message, "content", parts);
    wire_append(asking->writer, input, message);
}

/** A tool result's `output`: its one text, "" for nothing, and a list of parts for anything else. */
static cJSON *encode_output(responses_asking *asking, const forebay_ir_block *result) {
    if (result->content_count == 1 && result->content[0].kind == FOREBAY_IR_BLOCK_TEXT) {
        return asking->writer->status == SPISOR_OK ? cJSON_CreateString(result->content[0].text) : NULL;
    }
    cJSON *parts = wire_new_array(asking->writer);
    for (size_t index = 0; index < result->content_count; index++) {
        append_part(asking, parts, &result->content[index]);
    }
    if (asking->writer->status == SPISOR_OK && cJSON_GetArraySize(parts) == 0) {
        cJSON_Delete(parts);
        return cJSON_CreateString("");
    }
    return parts;
}

static void append_result(responses_asking *asking, cJSON *input, const forebay_ir_block *result) {
    cJSON *item = typed(asking->writer, "function_call_output");
    wire_set_text(asking->writer, item, "call_id", result->tool_use_id);
    wire_set(asking->writer, item, "output", encode_output(asking, result));
    wire_append(asking->writer, input, item);
}

/** Appends a user's turn: each tool result an item, and each run of other blocks between them a message. */
static void append_user_turn(responses_asking *asking, cJSON *input, const forebay_ir_message *message) {
    size_t run_start = 0;
    for (size_t index = 0; index <= message->content_count; index++) {
        int at_end = index == message->content_count;
        if (!at_end && message->content[index].kind != FOREBAY_IR_BLOCK_TOOL_RESULT) {
            continue;
        }
        if (index > run_start) {
            append_message(asking, input, "user", message->content + run_start, index - run_start);
        }
        if (!at_end) {
            append_result(asking, input, &message->content[index]);
        }
        run_start = index + 1;
    }
}

static void append_call(responses_asking *asking, cJSON *input, const forebay_ir_block *tool_use) {
    wire_writer *writer = asking->writer;
    cJSON *given = wire_json_of(writer, tool_use->input, "a tool use's input");
    char *arguments = given == NULL ? NULL : spisor_json_stringify(given);
    cJSON *item = typed(writer, "function_call");
    wire_set_text(writer, item, "call_id", tool_use->id);
    wire_set_text(writer, item, "name", tool_use->name);
    wire_set(writer, item, "arguments",
             arguments == NULL ? NULL : cJSON_CreateString(cJSON_IsNull(given) ? "{}" : arguments));
    spisor_memory_release(arguments);
    cJSON_Delete(given);
    wire_append(writer, input, item);
}

/** An assistant's turn being written into `input`. */
typedef struct assistant_turn {
    responses_asking *asking;
    cJSON *input;
    /** What the message of the next text had, its own to delete; NULL for none. */
    cJSON *noted;
    /** The parts of the noted message being filled, NULL outside one. */
    cJSON *parts;
    /** How many items of thinking end the turn so far. */
    int trailing_thinking;
} assistant_turn;

/** Begins the message the vendor wrote, under the `id` and `phase` it had. */
static void begin_noted_message(assistant_turn *turn) {
    wire_writer *writer = turn->asking->writer;
    cJSON *message = turn->noted;
    turn->noted = NULL;
    wire_set_text(writer, message, "role", "assistant");
    wire_set_text(writer, message, "status", "completed");
    wire_set(writer, message, "content", wire_new_array(writer));
    if (writer->status != SPISOR_OK) {
        cJSON_Delete(message);
        return;
    }
    cJSON *parts = cJSON_GetObjectItemCaseSensitive(message, "content");
    wire_append(writer, turn->input, message);
    turn->parts = writer->status == SPISOR_OK ? parts : NULL;
}

static cJSON *output_text(wire_writer *writer, const char *text) {
    cJSON *part = typed(writer, "output_text");
    wire_set_text(writer, part, "text", text);
    wire_set(writer, part, "annotations", wire_new_array(writer));
    wire_set(writer, part, "logprobs", wire_new_array(writer));
    return part;
}

static void append_said(assistant_turn *turn, const char *text) {
    wire_writer *writer = turn->asking->writer;
    if (turn->noted != NULL) {
        begin_noted_message(turn);
    }
    if (turn->parts != NULL) {
        wire_append(writer, turn->parts, output_text(writer, text));
        return;
    }
    cJSON *message = typed(writer, "message");
    wire_set_text(writer, message, "role", "assistant");
    wire_set_text(writer, message, "content", text);
    wire_append(writer, turn->input, message);
}

static void append_thinking(assistant_turn *turn, const forebay_ir_block *thinking) {
    cJSON *item = NULL;
    turn->parts = NULL;
    switch (responses_read_note(thinking->signature, turn->asking->origin, &item)) {
    case RESPONSES_NOTE_REASONING:
        wire_append(turn->asking->writer, turn->input, item);
        turn->trailing_thinking++;
        break;
    case RESPONSES_NOTE_MESSAGE:
        cJSON_Delete(turn->noted);
        turn->noted = item;
        break;
    case RESPONSES_NOTE_OUT_OF_MEMORY:
        wire_append(turn->asking->writer, turn->input, NULL);
        break;
    default:
        leave_out(turn->asking, thinking);
        break;
    }
}

/**
 * Takes back the thinking that nothing follows.
 *
 * @implNote A turn the user broke off may end in it: it led to nothing the conversation holds.
 */
static void drop_trailing_thinking(assistant_turn *turn) {
    for (; turn->trailing_thinking > 0 && turn->asking->writer->status == SPISOR_OK; turn->trailing_thinking--) {
        cJSON_DeleteItemFromArray(turn->input, cJSON_GetArraySize(turn->input) - 1);
        left_out_add(&turn->asking->left, "", "thinking that led to nothing");
    }
}

static void append_assistant_turn(responses_asking *asking, cJSON *input, const forebay_ir_message *message) {
    assistant_turn turn = {asking, input, NULL, NULL, 0};
    for (size_t index = 0; index < message->content_count; index++) {
        const forebay_ir_block *block = &message->content[index];
        if (block->kind == FOREBAY_IR_BLOCK_THINKING) {
            append_thinking(&turn, block);
        } else if (block->kind == FOREBAY_IR_BLOCK_TEXT) {
            append_said(&turn, block->text);
            turn.trailing_thinking = 0;
        } else if (block->kind == FOREBAY_IR_BLOCK_TOOL_USE) {
            turn.parts = NULL;
            append_call(asking, input, block);
            turn.trailing_thinking = 0;
        } else {
            leave_out(asking, block);
        }
    }
    drop_trailing_thinking(&turn);
    cJSON_Delete(turn.noted);
}

cJSON *responses_encode_input(responses_asking *asking, const forebay_ir_request *request) {
    cJSON *input = wire_new_array(asking->writer);
    if (request->has_system) {
        append_message(asking, input, "developer", request->system, request->system_count);
    }
    for (size_t index = 0; index < request->message_count; index++) {
        const forebay_ir_message *message = &request->messages[index];
        if (is_role(message, "assistant")) {
            append_assistant_turn(asking, input, message);
        } else if (is_role(message, "system") || is_role(message, "developer")) {
            append_message(asking, input, "developer", message->content, message->content_count);
        } else {
            append_user_turn(asking, input, message);
        }
    }
    responses_leave_refused_out(asking, input);
    return input;
}

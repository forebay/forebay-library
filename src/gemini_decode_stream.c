#include <stdio.h>
#include <string.h>

#include "gemini_stream.h"
#include "spisor/allocation.h"
#include "naula/json.h"
#include "spisor/json_write.h"
#include "wire_read.h"

static const char *const ERROR_READ[] = {"status", "message"};

static wire_reader *reader_of(gemini_decode_feed *feed) {
    return &feed->base.reader;
}

static void add_indexed(gemini_decode_feed *feed, uint32_t kind, uint64_t index) {
    forebay_ir_event *event = event_feed_add(&feed->base, kind);
    if (event != NULL) {
        event->index = index;
    }
}

static void close_block(gemini_decode_feed *feed) {
    if (feed->state.block_open) {
        add_indexed(feed, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, feed->state.index);
        feed->state.block_open = 0;
    }
}

/** Closes the open block and starts the next of `block_kind`; NULL once memory has run out. */
static forebay_ir_event *open_block(gemini_decode_feed *feed, uint32_t block_kind) {
    close_block(feed);
    feed->state.index = feed->state.next_index++;
    feed->state.block_open = 1;
    feed->state.block_kind = block_kind;
    forebay_ir_event *start = event_feed_add(&feed->base, FOREBAY_IR_EVENT_CONTENT_BLOCK_START);
    if (start != NULL) {
        start->index = feed->state.index;
        start->block_kind = block_kind;
    }
    return start;
}

static int is_open(const gemini_decode_feed *feed, uint32_t block_kind) {
    return feed->state.block_open && feed->state.block_kind == block_kind;
}

/** The extensions of a part's event: its other members in $partExtraRaw; NULL for none. */
static const spisor_value *part_extensions(gemini_decode_feed *feed, const cJSON *part, gemini_part_kind kind) {
    const spisor_value *extra = gemini_part_extra(reader_of(feed), part, kind);
    if (extra == NULL) {
        return NULL;
    }
    wire_extension_list extensions;
    wire_extensions_begin(reader_of(feed), &extensions, 1, 0);
    wire_extensions_put_value(reader_of(feed), &extensions, GEMINI_EXTENSION_PART_EXTRA_RAW, extra);
    return wire_extensions_finish(reader_of(feed), &extensions);
}

/** A delta of `delta_kind` holding `text` in the open block of `block_kind`, opened when it is not. */
static forebay_ir_event *add_delta(gemini_decode_feed *feed, uint32_t block_kind, uint32_t delta_kind) {
    if (!is_open(feed, block_kind)) {
        open_block(feed, block_kind);
    }
    forebay_ir_event *delta = event_feed_add(&feed->base, delta_kind);
    if (delta != NULL) {
        delta->index = feed->state.index;
    }
    return delta;
}

static void add_text(gemini_decode_feed *feed, const cJSON *part) {
    const char *text = wire_string(wire_member(part, "text"));
    const spisor_value *extensions = part_extensions(feed, part, GEMINI_PART_TEXT);
    if (text[0] == '\0' && extensions == NULL) {
        return;
    }
    forebay_ir_event *delta = add_delta(feed, FOREBAY_IR_BLOCK_TEXT, FOREBAY_IR_EVENT_TEXT_DELTA);
    if (delta != NULL) {
        delta->text = wire_copy_text(reader_of(feed), text);
        delta->extensions = extensions;
    }
}

static void add_thought(gemini_decode_feed *feed, const cJSON *part) {
    const char *text = wire_string(wire_member(part, "text"));
    const char *signature = wire_string(wire_member(part, "thoughtSignature"));
    const spisor_value *extensions = part_extensions(feed, part, GEMINI_PART_THOUGHT);
    if (text != NULL && text[0] != '\0') {
        forebay_ir_event *delta = add_delta(feed, FOREBAY_IR_BLOCK_THINKING, FOREBAY_IR_EVENT_THINKING_DELTA);
        if (delta != NULL) {
            delta->text = wire_copy_text(reader_of(feed), text);
            delta->extensions = extensions;
            extensions = NULL;
        }
    }
    if (signature != NULL) {
        forebay_ir_event *event =
            add_delta(feed, FOREBAY_IR_BLOCK_THINKING, FOREBAY_IR_EVENT_THINKING_SIGNATURE);
        if (event != NULL) {
            event->signature = wire_copy_text(reader_of(feed), signature);
            event->extensions = extensions;
        }
    }
}

static int holds_text(const cJSON *list, const char *text) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        if (strcmp(item->valuestring, text) == 0) {
            return 1;
        }
    }
    return 0;
}

/** JSON text this decoder wrote itself, read again; NULL only when memory runs out. */
static cJSON *kept_json(const char *kept) {
    cJSON *read = NULL;
    const char *reason = NULL;
    naula_json_parse_keeping_last_value((const uint8_t *)kept, strlen(kept), &read, &reason);
    return read;
}

/**
 * Keeps a function call's id among the ids the stream used: its own, or, for one without, the first
 * `<name>#<ordinal>` from 1 no earlier call used, as a body's calls get; that id in the reader's storage, or the own
 * id, NULL when memory runs out, the reader then told.
 */
static const char *use_call_id(gemini_decode_feed *feed, const char *id, const char *name) {
    const char *kept = feed->state.used_ids;
    cJSON *used = kept == NULL ? cJSON_CreateArray() : kept_json(kept);
    size_t length = strlen(name) + 22;
    char *given = id != NULL ? NULL : wire_take(reader_of(feed), length, 1);
    unsigned long long ordinal = 0;
    while (given != NULL && used != NULL) {
        snprintf(given, length, "%s#%llu", name, ++ordinal);
        if (!holds_text(used, given)) {
            break;
        }
    }
    const char *chosen = id != NULL ? id : given;
    cJSON *added = used == NULL || chosen == NULL ? NULL : cJSON_CreateString(chosen);
    int attached = added != NULL && cJSON_AddItemToArray(used, added);
    char *text = attached ? spisor_json_stringify(used) : NULL;
    if (!attached) {
        cJSON_Delete(added);
    }
    cJSON_Delete(used);
    if (text == NULL) {
        reader_of(feed)->out_of_memory = 1;
        return NULL;
    }
    if (feed->state.used_ids != feed->held->used_ids) {
        spisor_memory_release(feed->state.used_ids);
    }
    feed->state.used_ids = text;
    return chosen;
}

/**
 * A function call: a whole tool use block, its arguments one delta (none for absent ones, which the start's
 * $argsIsAbsent says), its other members in the start's extensions.
 */
static void add_function_call(gemini_decode_feed *feed, const cJSON *part) {
    wire_reader *reader = reader_of(feed);
    forebay_ir_block call;
    memset(&call, 0, sizeof call);
    const cJSON *function_call = wire_member(part, "functionCall");
    const char *name = wire_string_or_empty(wire_member(function_call, "name"));
    const char *own_id = wire_string(wire_member(function_call, "id"));
    const char *chosen = use_call_id(feed, own_id, name);
    const char *planned[] = {chosen};
    gemini_id_plan plan = {planned, own_id == NULL && chosen != NULL ? 1u : 0u, 0};
    gemini_decode_part(reader, part, &plan, &call);
    const cJSON *args = wire_member(wire_member(part, "functionCall"), "args");
    char *arguments = args == NULL ? NULL : spisor_json_stringify(args);
    if (arguments == NULL && args != NULL) {
        reader->out_of_memory = 1;
    }
    forebay_ir_event *start = open_block(feed, FOREBAY_IR_BLOCK_TOOL_USE);
    if (start != NULL) {
        start->tool_use_id = call.id;
        start->tool_name = call.name;
        start->extensions = call.extensions;
    }
    forebay_ir_event *delta = args == NULL ? NULL : event_feed_add(&feed->base, FOREBAY_IR_EVENT_TOOL_INPUT_DELTA);
    if (delta != NULL) {
        delta->index = feed->state.index;
        delta->partial_json = wire_copy_text(reader, arguments);
    }
    spisor_memory_release(arguments);
    feed->state.saw_tool_use = 1;
    close_block(feed);
}

/** A part that arrives whole, an image or one of no stream shape: a block start carrying it, then its stop. */
static void add_whole(gemini_decode_feed *feed, const cJSON *part, gemini_part_kind kind) {
    forebay_ir_block *block = wire_take(reader_of(feed), 1, sizeof *block);
    if (block == NULL) {
        return;
    }
    if (kind == GEMINI_PART_INLINE_DATA || kind == GEMINI_PART_FILE_DATA) {
        gemini_decode_part(reader_of(feed), part, NULL, block);
    } else {
        block->kind = FOREBAY_IR_BLOCK_UNKNOWN;
        block->raw = wire_copy_value(reader_of(feed), part);
    }
    forebay_ir_event *start = open_block(feed, block->kind);
    if (start != NULL) {
        start->block = block;
    }
    close_block(feed);
}

static void add_part(gemini_decode_feed *feed, const cJSON *part) {
    gemini_part_kind kind = gemini_part_kind_of(part);
    switch (kind) {
    case GEMINI_PART_FUNCTION_CALL:
        add_function_call(feed, part);
        break;
    case GEMINI_PART_THOUGHT:
        add_thought(feed, part);
        break;
    case GEMINI_PART_TEXT:
        add_text(feed, part);
        break;
    default:
        add_whole(feed, part, kind);
        break;
    }
}

/** An error frame's event: its `status` and `message`, its other members kept in `extensions`. */
static void add_error(gemini_decode_feed *feed, const cJSON *error) {
    forebay_ir_event *event = event_feed_add(&feed->base, FOREBAY_IR_EVENT_ERROR);
    if (event == NULL) {
        return;
    }
    wire_reader *reader = reader_of(feed);
    event->error_type = wire_copy_text(reader, wire_string(wire_member(error, "status")));
    event->message = wire_copy_text(reader, wire_string(wire_member(error, "message")));
    wire_extension_list extensions;
    wire_extensions_begin(reader, &extensions, 0, (size_t)cJSON_GetArraySize(error));
    wire_extensions_put_unconsumed(reader, &extensions, error, WIRE_KEYS_OF(ERROR_READ));
    event->extensions = wire_extensions_finish(reader, &extensions);
}

static void start_message(gemini_decode_feed *feed, const cJSON *frame) {
    if (feed->state.started) {
        return;
    }
    feed->state.started = 1;
    forebay_ir_event *start = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_START);
    if (start != NULL) {
        start->id = wire_copy_text(reader_of(feed), wire_string(wire_member(frame, "responseId")));
        start->model = wire_copy_text(reader_of(feed), wire_string(wire_member(frame, "modelVersion")));
        start->role = "assistant";
    }
}

/** The usage kept with the members of `usage` that are not null set over it, as JSON text; NULL out of memory. */
static char *merged_usage(const char *kept, const cJSON *usage) {
    cJSON *merged = kept == NULL ? cJSON_CreateObject() : kept_json(kept);
    const cJSON *member = NULL;
    cJSON_ArrayForEach(member, usage) {
        if (merged == NULL || cJSON_IsNull(member)) {
            continue;
        }
        cJSON *copy = cJSON_Duplicate(member, 1);
        int set = copy != NULL && (cJSON_GetObjectItemCaseSensitive(merged, member->string) != NULL
                                       ? cJSON_ReplaceItemInObjectCaseSensitive(merged, member->string, copy)
                                       : cJSON_AddItemToObject(merged, member->string, copy));
        if (!set) {
            cJSON_Delete(copy);
            cJSON_Delete(merged);
            merged = NULL;
        }
    }
    char *text = merged == NULL ? NULL : spisor_json_stringify(merged);
    cJSON_Delete(merged);
    return text;
}

/** Merges a frame's usage into the kept one, refusing it, as a body's is, when it says more is cached than prompted. */
static void merge_usage(gemini_decode_feed *feed, const cJSON *usage) {
    char *text = merged_usage(feed->state.usage, usage);
    if (text == NULL) {
        reader_of(feed)->out_of_memory = 1;
        return;
    }
    if (feed->state.usage != feed->held->usage) {
        spisor_memory_release(feed->state.usage);
    }
    feed->state.usage = text;
    cJSON *merged = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &merged,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    gemini_decode_usage(reader_of(feed), merged, &feed->base.refused);
    reader_of(feed)->out_of_memory |= out_of_memory;
    cJSON_Delete(merged);
}

/** The usage the message delta carries, read from its kept text into this feed's storage; NULL for none. */
static const forebay_ir_usage *kept_usage(gemini_decode_feed *feed) {
    const char *text = feed->state.usage;
    if (text == NULL) {
        return NULL;
    }
    cJSON *wire = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)text, strlen(text), &wire,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    const wire_refusal_reason *refused = NULL;
    const forebay_ir_usage *usage = gemini_decode_usage(reader_of(feed), wire, &refused);
    reader_of(feed)->out_of_memory |= out_of_memory;
    cJSON_Delete(wire);
    return usage;
}

/** The finish reason: the open block closed, the message delta and the message stop. */
static void finish_message(gemini_decode_feed *feed, const cJSON *finish_reason) {
    close_block(feed);
    feed->state.finished = 1;
    const forebay_ir_usage *usage = kept_usage(feed);
    wire_extension_list extensions;
    wire_extensions_begin(reader_of(feed), &extensions, 1, 0);
    wire_extensions_put_json(reader_of(feed), &extensions, GEMINI_EXTENSION_FINISH_REASON_RAW, finish_reason);
    const spisor_value *recorded = wire_extensions_finish(reader_of(feed), &extensions);
    forebay_ir_event *delta = event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_DELTA);
    if (delta != NULL) {
        delta->stop_reason =
            feed->state.saw_tool_use ? "tool_use" : gemini_stop_reason_to_ir(wire_string(finish_reason));
        delta->usage = usage;
        delta->extensions = recorded;
    }
    event_feed_add(&feed->base, FOREBAY_IR_EVENT_MESSAGE_STOP);
}

/**
 * A frame's events.
 *
 * @implNote A part after the finish reason is an error rather than a new block: a finished candidate has nothing more
 * to say, so whatever follows is a broken stream, and is not guessed at. Gemini sends no frame after its last one, so
 * the finish reason ends the message where it arrives.
 */
static void decode_frame(gemini_decode_feed *feed, const cJSON *frame) {
    const cJSON *error = wire_map(wire_member(frame, "error"));
    if (error != NULL) {
        add_error(feed, error);
        return;
    }
    start_message(feed, frame);
    const cJSON *usage = wire_map(wire_member(frame, "usageMetadata"));
    if (usage != NULL && !feed->state.finished) {
        merge_usage(feed, usage);
    }
    const cJSON *candidate = wire_map(cJSON_GetArrayItem(wire_list(wire_member(frame, "candidates")), 0));
    const cJSON *parts = wire_list(wire_member(wire_map(wire_member(candidate, "content")), "parts"));
    if (feed->state.finished && wire_map_count(parts) > 0) {
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, EVENT_FEED_CONTENT_AFTER_FINISH);
        return;
    }
    size_t count = wire_map_count(parts);
    const cJSON *part = NULL;
    for (size_t index = 0; index < count; index++) {
        part = wire_next_map(parts, part);
        add_part(feed, part);
    }
    const cJSON *finish_reason = wire_member(candidate, "finishReason");
    if (wire_string(finish_reason) != NULL && !feed->state.finished) {
        finish_message(feed, finish_reason);
    }
}

void gemini_decode_payload(gemini_decode_feed *feed, const char *payload, size_t length) {
    cJSON *frame = NULL;
    const char *reason = NULL;
    int out_of_memory = naula_json_parse_keeping_last_value((const uint8_t *)payload, length, &frame,
                                                            &reason) == NAULA_OUT_OF_MEMORY;
    reader_of(feed)->out_of_memory |= out_of_memory;
    if (cJSON_IsObject(frame)) {
        decode_frame(feed, frame);
    }
    cJSON_Delete(frame);
}

void gemini_decode_end(gemini_decode_feed *feed) {
    if (feed->state.ended) {
        return;
    }
    feed->state.ended = 1;
    if (!feed->state.finished) {
        event_feed_add_error(&feed->base, EVENT_FEED_INVALID_STREAM, EVENT_FEED_ENDED_BEFORE_FINISH);
    }
}

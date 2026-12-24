#ifndef RESPONSES_CODEC_H
#define RESPONSES_CODEC_H

#include <stddef.h>

#include "body_read.h"
#include "cJSON.h"
#include "forebay/ir.h"
#include "left_out.h"
#include "wire_reader.h"
#include "wire_refusal.h"
#include "wire_writer.h"

/** A request being written, as its argument asks for it: what found no place, and the last item of sealed thinking. */
typedef struct responses_asking {
    wire_writer *writer;
    const char *origin;
    const uint64_t *refused;
    size_t refused_count;
    int takes_sampling;
    /** The request's tools, by which a tool a search found is known. */
    const forebay_ir_tool *tools;
    size_t tool_count;
    left_out left;
    uint64_t last_sealed;
} responses_asking;

/** The wire object of an IR request that ir_check_request accepted; NULL once the writer has failed. */
cJSON *responses_encode_request_object(responses_asking *asking, const forebay_ir_request *request);

/** The `input` of a request: its system blocks and its messages as items. NULL once the writer has failed. */
cJSON *responses_encode_input(responses_asking *asking, const forebay_ir_request *request);

/**
 * Takes the sealed thinking of `input` out up to the last item that was refused, with the ids the messages after it had
 * beside it, and notes the last that stays.
 */
void responses_leave_refused_out(responses_asking *asking, cJSON *input);

/** A wire response as an IR response in the reader's storage; NULL once memory has run out. */
const forebay_ir_response *responses_decode_response(body_reading *reading, const cJSON *root);

/** The usage of a wire `usage` member, NULL when it is no object; `*refused` set when its cached tokens pass its input. */
const forebay_ir_usage *responses_decode_usage(wire_reader *reader, const cJSON *wire,
                                               const wire_refusal_reason **refused);

/** The IR stop reason of a response that ended, static text. */
const char *responses_stop_reason_of(const cJSON *response, int calls_a_tool);

/** The refusal of a tool call's `arguments` that is neither "" nor JSON this library can read. */
const wire_refusal_reason *responses_unreadable_arguments(void);

/** Whether an item is of `type`. */
int responses_is_type(const cJSON *item, const char *type);

/** The text of a message's part, its refusal for one that refuses; NULL for a part of any other kind. */
const char *responses_part_text(const cJSON *part);

/** What separates two texts of one reasoning item. */
#define RESPONSES_TEXT_BREAK "\n\n"

/**
 * What a reasoning item lets a user read, its summary's texts or else its own, RESPONSES_TEXT_BREAK between them; ""
 * for none, NULL once memory has run out.
 */
const char *responses_reasoning_text(wire_reader *reader, const cJSON *item);

/** The signature that gives a reasoning item back; NULL for one that holds no thinking, and once memory has run out. */
const char *responses_reasoning_note(wire_reader *reader, const cJSON *item, const char *origin);

/** The signature holding a message's `id` and `phase`; NULL for one without a phase, and once memory has run out. */
const char *responses_message_note(wire_reader *reader, const cJSON *item, const char *origin);

/** What a signature is to a request asking `origin`. */
typedef enum responses_note_kind {
    /** Another service's or another origin's. */
    RESPONSES_NOTE_FOREIGN,
    RESPONSES_NOTE_REASONING,
    RESPONSES_NOTE_MESSAGE,
    RESPONSES_NOTE_OUT_OF_MEMORY
} responses_note_kind;

/**
 * Reads a signature; `*item` is what it gives back, the caller's to delete, NULL for a foreign one. An item holds the
 * members the format gives it alone, since another vendor's answer could have brought a signature that looks like one.
 */
responses_note_kind responses_read_note(const char *signature, const char *origin, cJSON **item);

#endif

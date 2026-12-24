#ifndef OPENAI_CODEC_H
#define OPENAI_CODEC_H

#include <stddef.h>

#include "body_read.h"
#include "cJSON.h"
#include "forebay/ir.h"
#include "openai_keys.h"
#include "wire_reader.h"
#include "wire_refusal.h"
#include "wire_writer.h"

/** The refusal of a tool call's `function.arguments` that is neither "" nor JSON this library can read. */
const wire_refusal_reason *openai_unreadable_arguments(void);

/** The refusal of a usage whose cached tokens are more than its prompt tokens, which hold them. */
const wire_refusal_reason *openai_cached_past_prompt(void);

/** A wire request, which is a JSON object, as an IR request in the reader's storage; NULL once memory has run out. */
const forebay_ir_request *openai_decode_request(body_reading *reading, const cJSON *root);

/** A wire response as an IR response in the reader's storage; NULL once memory has run out. */
const forebay_ir_response *openai_decode_response(body_reading *reading, const cJSON *root);

/** How a message's `content` arrived, which writing restores. */
typedef enum openai_content_shape {
    OPENAI_CONTENT_PARTS,
    OPENAI_CONTENT_STRING,
    OPENAI_CONTENT_NULL,
    OPENAI_CONTENT_ABSENT
} openai_content_shape;

/** How many blocks a `content` reads as: 1 for a string, the objects of an array, else 0. */
size_t openai_content_block_count(const cJSON *content);

/**
 * Reads a `content` into the openai_content_block_count blocks at `blocks`: a string as one text block, an array's
 * objects as content parts.
 *
 * @return its shape: a string, null, absent, or anything else, which reads as parts.
 */
openai_content_shape openai_decode_content(wire_reader *reader, const cJSON *content, forebay_ir_block *blocks);

/**
 * The blocks of an assistant message: its `reasoning_content` as a thinking block, then its content, then its
 * `tool_calls` as tool use blocks, less those that are not whole when `is_cut` says the answer was cut off.
 *
 * @return the content's shape.
 */
openai_content_shape openai_decode_message_blocks(body_reading *reading, const cJSON *message, int is_cut,
                                                  const forebay_ir_block **blocks, size_t *count);

/**
 * The usage of a wire `usage` member, its input the prompt tokens less the cached ones; NULL when it is no object, and
 * once memory has run out. `*refused` is set to openai_cached_past_prompt when the cached tokens are more than the
 * prompt tokens.
 */
const forebay_ir_usage *openai_decode_usage(wire_reader *reader, const cJSON *wire,
                                            const wire_refusal_reason **refused);

/** The wire object of IR usage, its prompt tokens the input and the cache reads. NULL once the writer has failed. */
cJSON *openai_encode_usage(wire_writer *writer, const forebay_ir_usage *usage);

/** The IR stop reason of a wire finish reason, static text. */
const char *openai_stop_reason_to_ir(const char *finish_reason);

/** Whether an answer that finished for that reason may end in the middle of what the model wrote. */
int openai_is_cut_for(const char *finish_reason);

/** The wire finish reason of an IR stop reason, static text. */
const char *openai_stop_reason_to_wire(const char *stop_reason);

/** The wire object of an IR request that ir_check_request accepted; NULL once the writer has failed. */
cJSON *openai_encode_request_object(wire_writer *writer, const forebay_ir_request *request);

/** The wire object of an IR response that ir_check_response accepted; NULL once the writer has failed. */
cJSON *openai_encode_response_object(wire_writer *writer, const forebay_ir_response *response);

/** The content parts of IR blocks, a block with no content part shape left out. NULL once the writer has failed. */
cJSON *openai_encode_parts(wire_writer *writer, const forebay_ir_block *blocks, size_t count);

/** How a content holding no block is written. */
typedef enum openai_empty_content {
    OPENAI_EMPTY_AS_PARTS,
    OPENAI_EMPTY_AS_NULL,
    OPENAI_EMPTY_LEFT_OUT
} openai_empty_content;

/** When a content is written as a string rather than parts. */
typedef enum openai_string_rule {
    OPENAI_STRING_NEVER,
    /** When it is one plain text block. */
    OPENAI_STRING_ONE_PLAIN,
    /** When every block is plain text, their texts joined. */
    OPENAI_STRING_ALL_PLAIN
} openai_string_rule;

/**
 * Whether a block is text whose part would hold nothing but its text: its extensions hold no consumer member and no
 * note of this service, another service's notes being ones this service never writes.
 */
int openai_is_plain_text(const forebay_ir_block *block);

/** Sets `content` to the blocks: as `empty` says when there is none, a string when `rule` says so, and parts else. */
void openai_set_content(wire_writer *writer, cJSON *wire, const forebay_ir_block *blocks, size_t count,
                        openai_string_rule rule, openai_empty_content empty);

/** How an owner's extensions say an empty content was read: left out, null, parts, or else `otherwise`. */
openai_empty_content openai_empty_content_of(const spisor_value *extensions, openai_empty_content otherwise);

/**
 * Sets an assistant message's members from its blocks: the first thinking block's text as `reasoning_content`, the
 * other blocks but tool uses as `content`, as openai_set_content writes them, and the tool uses as `tool_calls`.
 */
void openai_set_assistant_members(wire_writer *writer, cJSON *message, const forebay_ir_block *blocks, size_t count,
                                  openai_string_rule rule, openai_empty_content empty);

#endif

#ifndef FOREBAY_PUBLIC_OPENAI_H
#define FOREBAY_PUBLIC_OPENAI_H

/**
 * @file
 * forebay-library's `openai` service: the OpenAI chat completions wire format to and from the IR of forebay/ir.h, the
 * bodies and the SSE stream and nothing of HTTP, URLs or keys. It keeps no state but a stream's, held by the handle the
 * caller opens and releases. A size-prefixed struct is read only up to its `size`; an array element has no size, and
 * changes only with the declaration's version. Bytes the caller hands in are borrowed for the call; what an answer or a
 * refusal points at is the provider's until the release for its kind. An answer the caller never filled, zeroed, is a
 * release that does nothing.
 *
 * Reading is lenient as the wire format is: a member of the wrong type reads as absent, a number that is no count from
 * 0 to 2^53 reads as absent where a count is read, an item of a list that is no object is skipped, and every member
 * nothing consumed is kept, so writing the IR back restores it. Every key of an owner's `extensions` that begins with
 * `$` is a service's own note, this service's named `$openai.<name>` (below, a note is called by its name, such as
 * `$finishReasonRaw`), and only this service reads its notes. The wire members a reading does not consume, a member
 * whose key begins with `$` among them, are kept under the note `$openai.extra`, which only this service writes back,
 * so a body another format reads never carries them. A written body holds no note, and every key a consumer put in
 * `extensions` without a `$` as it is.
 *
 * A finish reason reads as an IR stop reason: `stop` as `end_turn`, `length` as `max_tokens`, `tool_calls` as
 * `tool_use`, any other and none as `error`; and is written back the other way, any other IR reason as `stop`. Usage
 * reads `completion_tokens` as output, `total_tokens` as the total, `prompt_tokens_details.cached_tokens` as cache read
 * input, `prompt_tokens` less the cached tokens as input, since the IR's input counts no cache read, and
 * `completion_tokens_details.reasoning_tokens` as reasoning; every other member is kept in the usage's `extensions`, a
 * `*_details` member's under a record of that name. It is written back the same way, `prompt_tokens` the input and the
 * cache reads and the cache creation together, each count only when present. An image part's URL that is a
 * `data:<media type>;base64,<data>` URL, `;base64,` right before its first comma, reads as the image's media type,
 * every parameter before `;base64` kept in it, and data, any other as its `url`.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/ir.h"
#include "spisor/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/** A body to read: `bytes` of `length`, which may be NULL only when `length` is 0. First shape ends at `length`. */
typedef struct forebay_openai_body_argument {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
} forebay_openai_body_argument;

/** The request a body held, the provider's until release_request. First shape ends at `storage`. */
typedef struct forebay_openai_request_answer {
    uint32_t size;
    const forebay_ir_request *request;
    void *storage;
} forebay_openai_request_answer;

/** A request to write as a body, borrowed for the call. First shape ends at `request`. */
typedef struct forebay_openai_encode_request_argument {
    uint32_t size;
    const forebay_ir_request *request;
} forebay_openai_encode_request_argument;

/** The response a body held, the provider's until release_response. First shape ends at `storage`. */
typedef struct forebay_openai_response_answer {
    uint32_t size;
    const forebay_ir_response *response;
    void *storage;
} forebay_openai_response_answer;

/** A response to write as a body, borrowed for the call. First shape ends at `response`. */
typedef struct forebay_openai_encode_response_argument {
    uint32_t size;
    const forebay_ir_response *response;
} forebay_openai_encode_response_argument;

/**
 * Bytes the service wrote, a body of UTF-8 JSON or a stream's SSE text, `bytes` of `length` with a NUL after them, the
 * provider's until release_body. Every operation that writes bytes answers this, so one release serves them all.
 * `left_out` is what a request held that the format has no place for, named for a user and joined by commas, NULL for
 * nothing and for any other bytes. First shape ends at `storage`.
 */
typedef struct forebay_openai_body_answer {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    void *storage;
    const char *left_out;
} forebay_openai_body_answer;

/**
 * A stream being read, SSE text to IR events, the provider's from stream_decoder_open until release_stream_decoder. It
 * is used by one thread at a time. A feed that answers anything but OK leaves it as it was before that feed, so the
 * same piece may be fed again.
 */
typedef struct forebay_openai_stream_decoder forebay_openai_stream_decoder;

/**
 * A stream being written, IR events to SSE text, the provider's from stream_encoder_open until release_stream_encoder.
 * It is used by one thread at a time, and a feed that answers anything but OK leaves it as it was.
 */
typedef struct forebay_openai_stream_encoder forebay_openai_stream_encoder;

/**
 * The next piece of a stream for `decoder`: `bytes` of `length`, which may be NULL only when `length` is 0, split
 * anywhere, inside a line, a frame or a CRLF included. Borrowed for the call. First shape ends at `length`.
 */
typedef struct forebay_openai_stream_decode_argument {
    uint32_t size;
    forebay_openai_stream_decoder *decoder;
    const uint8_t *bytes;
    size_t length;
} forebay_openai_stream_decode_argument;

/** The events a feed completed, in order, the provider's until release_events. First shape ends at `storage`. */
typedef struct forebay_openai_events_answer {
    uint32_t size;
    const forebay_ir_event *events;
    size_t event_count;
    void *storage;
} forebay_openai_events_answer;

/** The next events of a stream for `encoder`, borrowed for the call. First shape ends at `event_count`. */
typedef struct forebay_openai_stream_encode_argument {
    uint32_t size;
    forebay_openai_stream_encoder *encoder;
    const forebay_ir_event *events;
    size_t event_count;
} forebay_openai_stream_encode_argument;

/**
 * The openai service. Every operation answers MALFORMED, before it allocates, for an argument or an answer absent or
 * short of its first shape, an answer that is not empty and `bytes` NULL beside a nonzero `length`; MALFORMED, with the
 * refusal saying what to repair, for a body that is not JSON this library can read (a string holding a NUL, `\u0000`,
 * among it), for a tool call whose `function.arguments` is neither "" nor such JSON, for a usage whose cached tokens
 * are more than its prompt tokens, and for an IR that breaks the rule its header states (a required text NULL, an array
 * NULL beside a nonzero count, a block or event kind the header does not name, a value tree spisor_value_check
 * refuses); and OUT_OF_MEMORY, with the answer empty. A number that is not finite (`1e400`) reads as null. First shape
 * ends at `release_refusal`.
 *
 * @revision 1
 */
typedef struct forebay_openai_definition {
    uint32_t size;
    void *context;
    /**
     * A body to an IR request. Each `system` message is lifted out of `messages` into `system`, its blocks appended in
     * order, and `$systemIsString` set on the request when one's content was a string; unless there is one system
     * message, first, of a string or a list and nothing else, `$systemLayout` keeps, for each, its position among the
     * messages, its block count, its shape (`isString`, `isNull`, `isAbsent`) and its other members (`extra`). A
     * message's string `content` is one text block with `$contentIsString` set, a null one sets `$contentIsNull`, an
     * absent one `$contentIsAbsent` and an empty list `$contentIsParts`; a list is its parts, `text` a text block,
     * `image_url` an image block whose other `image_url` members are kept in `$imageUrlRaw`, any other an unknown
     * block, a text or image part's other members kept as the block's. A `tool` message is one tool result block of its
     * `tool_call_id`, holding the content, its shape flagged on the block as a message's is. An assistant's
     * `reasoning_content` is a thinking block before the content and each of its `tool_calls` a tool use block after
     * it, the input the `function.arguments` text read as JSON (null when absent, the empty object when ""), the text
     * kept in `$argumentsRaw` when it is not the input's compact JSON, the function's other members in
     * `$functionExtraRaw` and the call's own as the block's. A tool's `function` gives its name, description and
     * parameters, the function's other members kept in `$functionExtraRaw` and the tool's own in its extensions, a
     * `type` other than `function` among them; a named `tool_choice` keeps its members apart alike. A string `stop` is
     * one stop sequence with `$stopIsString` set, a list each item as JavaScript's String writes it. `tool_choice`
     * `auto` and `none` are as they are, `required` is `any`, an object naming a function is `tool` with that name, and
     * any other string is kept as the type. `max_completion_tokens` is the maximum when there is no `max_tokens`,
     * `$maxTokensField` holding `max_tokens` when there is one; an absent `stream` sets `$streamIsAbsent`, and a stream
     * without `stream_options` `$streamOptionsIsAbsent`. `reasoning_effort` is the effort. A JSON root that is not an object reads as a request with
     * model "" and nothing else.
     */
    spisor_status (*decode_request)(void *context, const forebay_openai_body_argument *argument,
                                    forebay_openai_request_answer *answer, spisor_refusal *refusal);
    /**
     * An IR request to a body: `model`, `messages` (the system messages as `$systemLayout` places them when it holds
     * exactly the system blocks, else one leading `system` message when the request has system blocks; then each
     * message, a thinking block's text as `reasoning_content` and tool use blocks as `tool_calls`, their arguments the
     * `$argumentsRaw` text while it still reads as the input; each tool result block of a message other than a `tool`
     * one a `tool` message of its own, in order, the blocks around it messages of their own; blocks with no content
     * part shape left out), `tools`, `tool_choice`, `max_completion_tokens`, or `max_tokens` when `$maxTokensField` holds
     * that, `temperature`, `top_p`, the effort as `reasoning_effort`, `stop`, `stream` unless it is false and was absent, for a stream `stream_options`
     * asking for its usage unless `$streamOptionsIsAbsent` is set, then the request's own extensions. A content is
     * written as a string where it was read from one and is still one plain text block (text whose extensions hold only
     * another service's notes), as null where it was read null and nothing remains, as null for an assistant message
     * and an empty list for any other where nothing remains and no note says otherwise, and left out where it was
     * absent and nothing remains. A tool whose extensions name a `type` is written as its extensions alone; any other
     * is a `function` with its `$functionExtraRaw` members, its own extensions beside.
     */
    spisor_status (*encode_request)(void *context, const forebay_openai_encode_request_argument *argument,
                                    forebay_openai_body_answer *answer, spisor_refusal *refusal);
    /**
     * A body to an IR response from its first choice: the message's `reasoning_content` a thinking block, then its
     * content and its tool calls as a request's assistant message reads them, and the finish reason the stop reason.
     * The choice's `index` (`$choiceIndexRaw`), its finish reason as the wire wrote it (`$finishReasonRaw`), the
     * message's `role` (`$messageRoleRaw`), the choice's and the message's other members (`$choiceExtraRaw`,
     * `$messageExtraRaw`) and every later choice (`$extraChoicesRaw`) are kept so writing restores them, a list content
     * sets `$contentIsParts`, and an absent one `$contentIsAbsent`, which writing leaves out where a null one is null.
     * A JSON root that is not an object reads as a response with id and model "", stop reason "error" and nothing else.
     * Of an answer finished for `length` or `content_filter`, a tool call whose arguments are no such JSON is left out,
     * and the last one also when it has none, since it may have been cut before its first.
     */
    spisor_status (*decode_response)(void *context, const forebay_openai_body_argument *argument,
                                     forebay_openai_response_answer *answer, spisor_refusal *refusal);
    /**
     * An IR response to a body, `id`, `model`, `choices` and `usage`, restoring what decode_response kept; a content of
     * plain text blocks only is one string of their texts joined, unless `$contentIsParts` is set.
     */
    spisor_status (*encode_response)(void *context, const forebay_openai_encode_response_argument *argument,
                                     forebay_openai_body_answer *answer, spisor_refusal *refusal);
    /**
     * A new, empty stream decoder.
     *
     * @param decoder the consumer's empty handle, freed by `release_stream_decoder`. Required.
     * @return OK; MALFORMED for a NULL `decoder` or one already holding a decoder.
     */
    spisor_status (*stream_decoder_open)(void *context, forebay_openai_stream_decoder **decoder,
                                         spisor_refusal *refusal);
    /**
     * Feeds a piece of SSE text and answers the IR events of the frames it completed: a line ends at LF, one CR before
     * it dropped; a frame ends at a blank line and is its `data:` lines joined with LF; a comment, any other field, a
     * frame of no JSON object and an empty one yield nothing. The first frame that is not an error opens the message
     * (`message_start` of its `id` and `model`, the delta's `role` or `assistant`). Of the first choice's delta,
     * `reasoning_content` streams into a thinking block, `content` into a text block, and each tool call into a tool
     * use block per its `index` (0 when absent), its first fragment carrying the id and name; each block opens on its
     * first fragment, numbered in the order they open. A `finish_reason` closes every open block in that order and is
     * the stop reason, and the last `usage` any frame carries is the usage. A delta carrying content after the finish
     * reason is an error event of type `invalid_stream`, never a delta to a closed block, and so is a frame holding a
     * choice other than the first (an `index` that is not 0, or a second choice), which yields nothing else. A frame
     * holding an `error` object is an error event of its `type` and `message`, its other members kept in `extensions`.
     * When an answer was cut off (a finish for `length` or `content_filter`, an error, an end before any), the arguments
     * of its last call end in a `{` where it has none, so it is never read as a call that takes none.
     * `[DONE]` closes what is open, writes the message delta once and the message stop, or is an `invalid_stream` error
     * when no message started; nothing after it yields anything. MALFORMED when `decoder` is NULL, and, the
     * decoder left as it was, for a usage refused as a body's is and for the 4097th piece of content of one answer.
     */
    spisor_status (*stream_decode)(void *context, const forebay_openai_stream_decode_argument *argument,
                                   forebay_openai_events_answer *answer, spisor_refusal *refusal);
    /**
     * Feeds a last piece, possibly empty, then ends the stream: an unterminated last line and a frame with no blank
     * line after it yield their events as a complete one would. A stream that had no `[DONE]` then writes the message
     * delta and stop when it had a finish reason, and an error event of type `invalid_stream` naming the truncation
     * when it had none; a stream that ended yields nothing more.
     */
    spisor_status (*stream_decode_finish)(void *context, const forebay_openai_stream_decode_argument *argument,
                                          forebay_openai_events_answer *answer, spisor_refusal *refusal);
    /**
     * A new stream encoder.
     *
     * @param encoder the consumer's empty handle, freed by `release_stream_encoder`. Required.
     * @return OK; MALFORMED for a NULL `encoder` or one already holding an encoder.
     */
    spisor_status (*stream_encoder_open)(void *context, forebay_openai_stream_encoder **encoder,
                                         spisor_refusal *refusal);
    /**
     * The SSE text of the events, each a `data:` line and a blank line: a chunk of the message start's `id` and `model`
     * whose first choice's delta is the role, of a text delta's `content`, a thinking delta's `reasoning_content`, a
     * tool use block start's call (`id`, `type` function, `function` with the name and empty `arguments`) and a tool
     * input delta's `arguments`, each tool call numbered from 0 in the order its block started; a message delta's
     * `finish_reason` (`stop` for none) and `usage`, each count it lacks taken from the message start's usage; `[DONE]`
     * for the message stop; and `{"error":...}` of an error's `message`, `type` and extensions. A text or thinking
     * block start, a block that arrives whole (the stream has no part for one), a thinking signature and a block stop
     * write nothing. MALFORMED when `encoder` is NULL and for an event the header does not name.
     */
    spisor_status (*stream_encode)(void *context, const forebay_openai_stream_encode_argument *argument,
                                   forebay_openai_body_answer *answer, spisor_refusal *refusal);
    /**
     * Writes the last events, possibly none, then ends the stream; an OpenAI stream needs nothing after them.
     */
    spisor_status (*stream_encode_finish)(void *context, const forebay_openai_stream_encode_argument *argument,
                                          forebay_openai_body_answer *answer, spisor_refusal *refusal);
    void (*release_request)(void *context, forebay_openai_request_answer *answer);
    void (*release_body)(void *context, forebay_openai_body_answer *answer);
    void (*release_response)(void *context, forebay_openai_response_answer *answer);
    void (*release_events)(void *context, forebay_openai_events_answer *answer);
    /** Frees a stream decoder, NULL doing nothing. */
    void (*release_stream_decoder)(void *context, forebay_openai_stream_decoder *decoder);
    /** Frees a stream encoder, NULL doing nothing. */
    void (*release_stream_encoder)(void *context, forebay_openai_stream_encoder *encoder);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
} forebay_openai_definition;

/** The static forebay_openai_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_openai_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif

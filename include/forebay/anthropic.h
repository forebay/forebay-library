#ifndef FOREBAY_PUBLIC_ANTHROPIC_H
#define FOREBAY_PUBLIC_ANTHROPIC_H

/**
 * @file
 * forebay-library's `anthropic` service: the Anthropic Messages wire format to and from the IR of forebay/ir.h. It
 * keeps no state but a stream's, held by the handle the caller opens and releases. A size-prefixed struct is read only
 * up to its `size`; an array element has no size and never changes. Bytes the caller
 * hands in are borrowed for the call; what an answer or a refusal points at is the library's until the release for its
 * kind. An answer the caller never filled, zeroed, is a release that does nothing.
 *
 * Reading is lenient as the wire format is: a member of the wrong type reads as absent, a number past what a count can
 * hold reads as absent, and every member nothing consumed is kept, so writing the IR back restores it. Every key of an
 * owner's `extensions` that begins with `$` is a service's own note, this service's named `$anthropic.<name>` (below, a
 * note is called by its name, such as `$contentIsString`), and only this service reads its notes. The wire members a
 * reading does not consume, a member whose key begins with `$` among them, are kept under the note `$anthropic.extra`,
 * which only this service writes back, so a body another format reads never carries them. A written body holds no note,
 * and every key a consumer put in `extensions` without a `$` as it is.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/ir.h"
#include "forebay/pair.h"
#include "forebay/reply.h"
#include "forebay/listing.h"
#include "spisor/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * A body to read: `bytes` of `length`, which may be NULL only when `length` is 0. `headers` are the client's headers
 * `decode_request` forwards, a later pair with a name already given replacing the earlier one, names compared ignoring
 * case; `decode_response` ignores them. `shares_conversation` is 1 for the request of a client whose conversation may also go
 * to the application's own service, which `decode_request` then reads as own_service_body says; the lines the host wrote for
 * the user before an answer it takes off any request. First shape ends at `length`.
 */
typedef struct forebay_anthropic_body_argument {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t shares_conversation;
} forebay_anthropic_body_argument;

/**
 * The request a body held, the library's until release_request, and the client's `forwarded_headers`, each name lower
 * cased and once. A body that is no JSON object, or no JSON this library can read, holds no `request`: `reply_kind` is
 * FOREBAY_REPLY_INVALID_REQUEST, and `status` and `message` are the reply to answer with, static text. First shape ends
 * at `storage`.
 */
typedef struct forebay_anthropic_request_answer {
    uint32_t size;
    const forebay_ir_request *request;
    void *storage;
    const forebay_pair *forwarded_headers;
    size_t forwarded_header_count;
    /** A forebay_reply_kind, 0 when the body was read. */
    uint32_t reply_kind;
    uint32_t status;
    const char *message;
} forebay_anthropic_request_answer;

/** A request to write as a body, borrowed for the call. First shape ends at `request`. */
typedef struct forebay_anthropic_encode_request_argument {
    uint32_t size;
    const forebay_ir_request *request;
} forebay_anthropic_encode_request_argument;

/** The response a body held, the library's until release_response. First shape ends at `storage`. */
typedef struct forebay_anthropic_response_answer {
    uint32_t size;
    const forebay_ir_response *response;
    void *storage;
} forebay_anthropic_response_answer;

/**
 * A response to write as a body, borrowed for the call, `shares_conversation` 1 as in forebay_anthropic_body_argument. First
 * shape ends at `response`.
 */
typedef struct forebay_anthropic_encode_response_argument {
    uint32_t size;
    const forebay_ir_response *response;
    uint32_t shares_conversation;
} forebay_anthropic_encode_response_argument;

/**
 * Bytes the service wrote, a body of UTF-8 JSON or a stream's SSE text, `bytes` of `length` with a NUL after them, the
 * provider's until release_body. Every operation that writes bytes answers this, so one release serves them all. The
 * reply the bytes go out in follows them: `status` the HTTP status, 0 when another decision names it (an error body's
 * is the one the reply it writes came with) or the bytes are no reply (a request body); `content_type` the bytes' media
 * type; and `headers` the reply's headers, `content-type` among them, each name once. They are static text, and an
 * answer short of `header_count` gets none of them. `left_out` is what a request held that the format has no place for,
 * named for a user and joined by commas, NULL for nothing and for any other bytes. First shape ends at `storage`.
 */
typedef struct forebay_anthropic_body_answer {
    uint32_t size;
    const uint8_t *bytes;
    size_t length;
    void *storage;
    uint32_t status;
    const char *content_type;
    const forebay_pair *headers;
    size_t header_count;
    const char *left_out;
} forebay_anthropic_body_answer;

/**
 * A stream being read, SSE text to IR events, the library's from stream_decoder_open until release_stream_decoder. It
 * is used by one thread at a time. A feed that answers anything but OK leaves it as it was before that feed, so the
 * same piece may be fed again; stream_decode_finish leaves it empty, ready for a new stream.
 */
typedef struct forebay_anthropic_stream_decoder forebay_anthropic_stream_decoder;

/**
 * A stream being written, IR events to SSE text, the library's from stream_encoder_open until release_stream_encoder.
 * It is used by one thread at a time, and a feed that answers anything but OK leaves it as it was.
 */
typedef struct forebay_anthropic_stream_encoder forebay_anthropic_stream_encoder;

/**
 * The next piece of a stream for `decoder`: `bytes` of `length`, which may be NULL only when `length` is 0, split
 * anywhere, inside a line, a frame or a CRLF included. Borrowed for the call. First shape ends at `length`.
 */
typedef struct forebay_anthropic_stream_decode_argument {
    uint32_t size;
    forebay_anthropic_stream_decoder *decoder;
    const uint8_t *bytes;
    size_t length;
} forebay_anthropic_stream_decode_argument;

/** The events a feed completed, in order, the library's until release_events. First shape ends at `storage`. */
typedef struct forebay_anthropic_events_answer {
    uint32_t size;
    const forebay_ir_event *events;
    size_t event_count;
    void *storage;
} forebay_anthropic_events_answer;

/**
 * The next events of a stream for `encoder`, borrowed for the call, `shares_conversation` 1 as in
 * forebay_anthropic_body_argument. First shape ends at `event_count`.
 */
typedef struct forebay_anthropic_stream_encode_argument {
    uint32_t size;
    forebay_anthropic_stream_encoder *encoder;
    const forebay_ir_event *events;
    size_t event_count;
    uint32_t shares_conversation;
} forebay_anthropic_stream_encode_argument;

/**
 * An Anthropic error body to write: the reply it is, which names the wire's `error.type`, and the `message`, required,
 * empty allowed. The HTTP status is the caller's to send. First shape ends at `message`.
 */
typedef struct forebay_anthropic_error_argument {
    uint32_t size;
    /** A forebay_reply_kind. */
    uint32_t reply_kind;
    const char *message;
} forebay_anthropic_error_argument;

/**
 * What a `/v1/models` body lists: the entries routing's `model_entries` answered, in order, each written as it is, so
 * which models are listed, under which name and with which limits is routing's decision and none of this service's.
 * `models` may be NULL beside a 0 count. `providers` names who provides each, at the same index, as `entry_sources` tells it;
 * none, a 0 count, leaves it out of every model. Borrowed for the call. First shape ends at `model_count`.
 */
typedef struct forebay_anthropic_model_listing_argument {
    uint32_t size;
    const forebay_catalog_model *models;
    size_t model_count;
    const char *const *providers;
    size_t provider_count;
} forebay_anthropic_model_listing_argument;

/**
 * One model to look up among the entries a listing writes, and `id`, required, the model id already URL-decoded by the
 * caller. `providers` is a listing's. Borrowed for the call. First shape ends at `id`.
 */
typedef struct forebay_anthropic_model_lookup_argument {
    uint32_t size;
    const forebay_catalog_model *models;
    size_t model_count;
    const char *id;
    const char *const *providers;
    size_t provider_count;
} forebay_anthropic_model_lookup_argument;

/**
 * The body of a lookup, the library's until release_model_lookup: the listed model when `found` is 1, or the
 * `not_found_error` body when it is 0, and the reply it goes out in as forebay_anthropic_body_answer has it: `status`
 * 200 or 404, `content_type` and `headers`. First shape ends at `storage`.
 */
typedef struct forebay_anthropic_model_lookup_answer {
    uint32_t size;
    uint32_t found;
    const uint8_t *bytes;
    size_t length;
    void *storage;
    uint32_t status;
    const char *content_type;
    const forebay_pair *headers;
    size_t header_count;
} forebay_anthropic_model_lookup_answer;

/**
 * An upstream's own 429 to answer the client: its response `upstream_headers`, a later pair with a name already given
 * replacing the earlier one, names compared ignoring case; `reset_at`, epoch milliseconds, when `has_reset_at` is 1;
 * `now`, epoch milliseconds, which both numbers must hold exactly (at most 2^53 in size); and the zone the caller names
 * the reset in, which it reads because C does no zone lookup: `offset_minutes` the zone's offset from UTC at the reset
 * instant, within 1440 either way, and its short names at that instant, `zone_en_us` as the en-US locale writes it and
 * `zone_en_gb` as the en-GB locale does, each required and not empty. The reply names the zone by its en-US name,
 * unless that is an offset (`GMT+` or `GMT-` and more) and the en-GB name is not, which then names it; an argument
 * short of `zone_en_gb` names it by `zone_en_us` as given. Borrowed for the call. First shape ends at `zone_en_us`.
 */
typedef struct forebay_anthropic_rate_limit_argument {
    uint32_t size;
    const forebay_pair *upstream_headers;
    size_t upstream_header_count;
    uint32_t has_reset_at;
    double reset_at;
    double now;
    int64_t offset_minutes;
    const char *zone_en_us;
    const char *zone_en_gb;
} forebay_anthropic_rate_limit_argument;

/**
 * A reply to send as it is: the HTTP `status`, its `headers` each name once, and the `body` as UTF-8 JSON text. The
 * provider's until release_reply. First shape ends at `storage`.
 */
typedef struct forebay_anthropic_reply_answer {
    uint32_t size;
    uint32_t status;
    const forebay_pair *headers;
    size_t header_count;
    const char *body;
    void *storage;
} forebay_anthropic_reply_answer;

/**
 * What a request is to the proxy. Append-only: a published value keeps its number. A proxy that does not know one treats
 * the request as OTHER_PROMPT, so no prompt leaves this computer by a way nobody chose.
 */
typedef enum forebay_anthropic_route_kind {
    FOREBAY_ANTHROPIC_ROUTE_MESSAGES = 1,
    FOREBAY_ANTHROPIC_ROUTE_MODEL_LIST = 2,
    FOREBAY_ANTHROPIC_ROUTE_MODEL_LOOKUP = 3,
    FOREBAY_ANTHROPIC_ROUTE_PASS_THROUGH = 4,
    FOREBAY_ANTHROPIC_ROUTE_COUNT_TOKENS = 5,
    /** A request that carries a prompt, or may, and that no provider takes, such as a batch. */
    FOREBAY_ANTHROPIC_ROUTE_OTHER_PROMPT = 6
} forebay_anthropic_route_kind;

/**
 * A request's HTTP `method` and `path`, which may hold a query, and `has_body` 1 for one that came with a body, which
 * a GET may too. An argument whose size ends before `has_body` counts as with one. Borrowed for the call. First shape
 * ends at `path`.
 */
typedef struct forebay_anthropic_route_argument {
    uint32_t size;
    const char *method;
    const char *path;
    uint32_t has_body;
} forebay_anthropic_route_argument;

/**
 * What the request is; for a lookup `model_id` is the text after `/v1/models/`, not URL-decoded, the library's until
 * release_route. For every kind, `key_headers` names the headers Anthropic's API carries a key in, `x-api-key`, for
 * routing's pass_through to drop when they carry the placeholder, since routing may pass any request through. An answer
 * whose `size` ends before `key_header_count` is answered without them. The names are static and outlive the answer.
 * First shape ends at `storage`.
 */
typedef struct forebay_anthropic_route_answer {
    uint32_t size;
    /** A forebay_anthropic_route_kind. */
    uint32_t kind;
    const char *model_id;
    void *storage;
    const char *const *key_headers;
    size_t key_header_count;
} forebay_anthropic_route_answer;

/**
 * An upstream reply's response `headers` to read the reset from, a later pair with a name already given replacing the
 * earlier one, names compared ignoring case, and `now`, epoch milliseconds, an exact number (at most 2^53 in size).
 * Borrowed for the call. First shape ends at `now`.
 */
typedef struct forebay_anthropic_reset_argument {
    uint32_t size;
    const forebay_pair *headers;
    size_t header_count;
    double now;
} forebay_anthropic_reset_argument;

/**
 * When the upstream's limit resets, `reset_at` epoch milliseconds, when `has_reset_at` is 1. It owns nothing, so it has
 * no release. First shape ends at `reset_at`.
 */
typedef struct forebay_anthropic_reset_answer {
    uint32_t size;
    uint32_t has_reset_at;
    double reset_at;
} forebay_anthropic_reset_answer;

/**
 * A request's body as the application's own service takes it: `bytes` of `length`, a NUL after them, the library's until
 * release_own_service_body, when `is_cut` is 1, and none when it is 0, the body then to be sent as it came. First shape
 * ends at `storage`.
 */
typedef struct forebay_anthropic_own_body_answer {
    uint32_t size;
    uint32_t is_cut;
    const uint8_t *bytes;
    size_t length;
    void *storage;
} forebay_anthropic_own_body_answer;

/** The models a request names, each once, none when that cannot be told. First shape ends at `storage`. */
typedef struct forebay_anthropic_prompt_models_answer {
    uint32_t size;
    const char *const *models;
    size_t model_count;
    void *storage;
} forebay_anthropic_prompt_models_answer;

/**
 * The anthropic service. Every operation answers MALFORMED, before it allocates, for an argument or an answer absent or
 * short of its first shape, an answer that is not empty and `bytes` NULL beside a nonzero `length`; MALFORMED, with the
 * refusal saying what to repair, for a body `decode_response` is given that is not JSON and for an IR that breaks the
 * rule its header states (a required text NULL, an array NULL beside a nonzero count, a block kind the header does not
 * name, a value tree spisor_value_check refuses, which includes every `extensions` record and an unknown block's
 * `raw`); and OUT_OF_MEMORY, with the answer empty. JSON this library cannot read, a string holding a NUL (`\u0000`),
 * is refused by `decode_response` as a body that is not JSON, and a number that is not finite (`1e400`) reads as null,
 * as JSON.stringify writes it. First shape ends at `release_refusal`.
 *
 * @revision 1
 */
typedef struct forebay_anthropic_definition {
    uint32_t size;
    void *context;
    /**
     * A body to an IR request, as `anthropic-translator`'s decodeRequest does. A string `content` or `system` becomes
     * one text block with `$contentIsString` or `$systemIsString` set, and a body with no `max_tokens` sets
     * `$maxTokensIsAbsent`. `thinking`'s members beside its type and budget are kept in `$thinkingExtra`, and a `display`
     * of `summarized` shows the thinking. The effort is `output_config`'s, or the last one a system turn set: right after a
     * user turn with new input it counts for that turn, else from the next such turn on. A `format` that is a JSON Schema
     * is the answer's, and `output_config`'s other members are kept in `$outputConfigExtra`. A body that
     * is not JSON, holds a NUL in a string, or whose root is not an object is answered OK with the invalid-request reply of the answer, not
     * MALFORMED, which stays for a misused argument or answer, among them an answer short of the one that holds the
     * reply. The argument's headers are answered as the client's `forwarded_headers`, without `authorization`,
     * `x-api-key`, `host`, `content-length`, `accept-encoding`, `connection`, `keep-alive`, `proxy-authenticate`,
     * `proxy-authorization`, `proxy-connection`, `te`, `trailer`, `transfer-encoding` and `upgrade`.
     */
    spisor_status (*decode_request)(void *context, const forebay_anthropic_body_argument *argument,
                                    forebay_anthropic_request_answer *answer, spisor_refusal *refusal);
    /**
     * An IR request to a body, as encodeRequest does, the members in the order it builds them: `application/json`,
     * status 0, since a request body is sent upstream and never answered. A message of a role Anthropic does not take
     * (OpenAI's `tool`) joins the user turn before it, or opens a user turn the next user message joins, as `user`.
     * Anthropic requires `max_tokens`, so a request with no maximum that no Anthropic body left out
     * (`$maxTokensIsAbsent`) is given 32000, or 4096 past its thinking budget when that is more.
     */
    spisor_status (*encode_request)(void *context, const forebay_anthropic_encode_request_argument *argument,
                                    forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * A body to an IR response, as decodeResponse does. The stop reason is a known one as it is, any other or none
     * "error", and the wire's own is kept in `$stopReasonRaw`, with `$stopSequenceRaw`, `$typeRaw` and `$roleRaw`
     * beside it, so writing restores them. A JSON root that is not an object reads as a response with id and model "",
     * stop reason "error", no blocks, no usage and no extensions.
     */
    spisor_status (*decode_response)(void *context, const forebay_anthropic_body_argument *argument,
                                     forebay_anthropic_response_answer *answer, spisor_refusal *refusal);
    /**
     * An IR response to a body, as encodeResponse does, the members in the order it builds them, answered as a 200
     * `application/json` reply.
     */
    spisor_status (*encode_response)(void *context, const forebay_anthropic_encode_response_argument *argument,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * A new, empty stream decoder.
     *
     * @param decoder the consumer's empty handle, freed by `release_stream_decoder`. Required.
     * @return OK; MALFORMED for a NULL `decoder` or one already holding a decoder.
     */
    spisor_status (*stream_decoder_open)(void *context, forebay_anthropic_stream_decoder **decoder,
                                         spisor_refusal *refusal);
    /**
     * Feeds a piece of SSE text and answers the IR events of the frames it completed, as `anthropic-translator`'s
     * stream decoder does: a line ends at LF, one CR before it dropped (a lone CR ends no line); a frame ends at a
     * blank line and is its `data:` lines joined with LF; a comment, any other field, a `ping`, a frame of another type
     * or of no JSON (JSON that cannot be parsed, holds a NUL in a string or is not valid UTF-8, is no JSON here, where
     * a body is refused, and where a TypeScript TextDecoder would read U+FFFD instead), and a delta of another type
     * yield nothing. A message delta keeps its stop sequence in `$stopSequenceRaw`, and a message start's and a message
     * delta's other members are kept in `extensions`. An index that is no count from 0 to 2^53 reads as 0. MALFORMED
     * when `decoder` is NULL.
     */
    spisor_status (*stream_decode)(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                   forebay_anthropic_events_answer *answer, spisor_refusal *refusal);
    /**
     * Feeds a last piece, possibly empty, then ends the stream: an unterminated last line and a frame with no blank
     * line after it yield their event as a complete one would. A stream that had neither a `message_stop` nor an error
     * frame by then ends in a message stop when a message delta gave its stop reason, and else in an error event of
     * type `invalid_stream`, so one that was cut, is empty or is no event stream never reads as a complete answer.
     */
    spisor_status (*stream_decode_finish)(void *context, const forebay_anthropic_stream_decode_argument *argument,
                                          forebay_anthropic_events_answer *answer, spisor_refusal *refusal);
    /**
     * A new stream encoder.
     *
     * @param encoder the consumer's empty handle, freed by `release_stream_encoder`. Required.
     * @return OK; MALFORMED for a NULL `encoder` or one already holding an encoder.
     */
    spisor_status (*stream_encoder_open)(void *context, forebay_anthropic_stream_encoder **encoder,
                                         spisor_refusal *refusal);
    /**
     * The SSE text of the events, one `event:` and one `data:` line and a blank line per event, as the translator's
     * stream encoder writes them, with its defaults for what an event leaves NULL. Every feed answers the reply the
     * stream's first bytes begin: 200, `text/event-stream`, and `cache-control: no-cache` among its headers. A content
     * block start of a block that arrives whole, an image or an unknown one, writes that block as a message's content
     * does. MALFORMED when `encoder` is NULL, for an event of a kind the header does not name, and a content block
     * start that breaks ir.h's rule for one.
     */
    spisor_status (*stream_encode)(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                   forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * Writes the last events, possibly none, then ends the stream; an Anthropic stream needs nothing after them. Its
     * reply is stream_encode's.
     */
    spisor_status (*stream_encode_finish)(void *context, const forebay_anthropic_stream_encode_argument *argument,
                                          forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * The body of an Anthropic error, `{"type":"error","error":{"type":<type>,"message":<message>}}`, with the message
     * escaped as JSON text and the type the reply kind's: `loader_proxy_error` for a proxy error, `api_error` for an
     * API error and a provider failure, `invalid_request_error` for an invalid request and `rate_limit_error` for a
     * rate limit. The reply is `application/json` and status 0: its status is the one the decision that chose the reply
     * named. MALFORMED, naming the member, for a reply kind the header does not name and a NULL `message`.
     */
    spisor_status (*error_envelope)(void *context, const forebay_anthropic_error_argument *argument,
                                    forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * The `/v1/models` body: every entry in order, each as `type`, `id`, `display_name` (its name), `created_at` the
     * fixed 2025-01-01T00:00:00Z, `max_input_tokens` and `max_tokens` when it has those limits, and `provider`, which
     * is no member of the format, when the argument names it, inside `data`,
     * `first_id` and `last_id` (null for no entry) and `has_more` false, as a 200 `application/json` reply. MALFORMED,
     * naming the member, for a NULL `models` beside a count, an entry whose `id` or `name` is NULL, a NULL provider and
     * another count of providers than 0 or that of the models.
     */
    spisor_status (*model_listing)(void *context, const forebay_anthropic_model_listing_argument *argument,
                                   forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * One model of `/v1/models/<id>`: the first entry `id` names, written as the listing writes it, with `found` 1, or
     * `{"type":"error","error":{"type":"not_found_error","message":"model not found: <id>"}}` with `found` 0, answered
     * as a 200 or a 404 `application/json` reply. MALFORMED, naming the member, as `model_listing` for the entries and
     * for a NULL `id`. An empty `id` is not a lookup: `/v1/models/` belongs to `model_listing`, as the TypeScript
     * routes it, and `model_lookup` answers not found for it.
     */
    spisor_status (*model_lookup)(void *context, const forebay_anthropic_model_lookup_argument *argument,
                                  forebay_anthropic_model_lookup_answer *answer, spisor_refusal *refusal);
    /**
     * The reply to an upstream's own 429, as the proxy's `rateLimitReply` answers it: status 429; the upstream headers
     * without `content-encoding`, `content-length`, `x-hub-rate-limited` and `x-hub-retry-after-ms`; the reset the
     * latest of `reset_at` (0 when absent or negative) and the one `reset_time` reads from the upstream headers with
     * `now`; `content-type` set to `application/json` and `retry-after` to the seconds from `now` to the reset,
     * rounded up, or 60 when the reset is not after `now`; `anthropic-ratelimit-unified-status` set to `rejected` and
     * `anthropic-ratelimit-unified-reset` to the reset in whole seconds (`now` when there is none) only when the
     * upstream sent none. A header set again keeps its position and one added follows the others. The body is
     * `{"type":"error","error":{"type": "rate_limit_error","message":...}}`, the message "You've hit your usage limit",
     * a middle dot (U+00B7), then " resets at <h:mm AM> <zone>", the time the reset plus `offset_minutes` read as a
     * clock, or " try again later" when the reset is not after `now`. MALFORMED, naming the member, for a NULL
     * `upstream_headers` beside a count, a pair with no name or no value, a `reset_at` or `now` that is not an exact
     * number, an `offset_minutes` out of range and a NULL or empty zone name the argument reaches.
     */
    spisor_status (*rate_limit_reply)(void *context, const forebay_anthropic_rate_limit_argument *argument,
                                      forebay_anthropic_reply_answer *answer, spisor_refusal *refusal);
    void (*release_request)(void *context, forebay_anthropic_request_answer *answer);
    void (*release_body)(void *context, forebay_anthropic_body_answer *answer);
    void (*release_response)(void *context, forebay_anthropic_response_answer *answer);
    void (*release_events)(void *context, forebay_anthropic_events_answer *answer);
    /** Frees a stream decoder, NULL doing nothing. */
    void (*release_stream_decoder)(void *context, forebay_anthropic_stream_decoder *decoder);
    /** Frees a stream encoder, NULL doing nothing. */
    void (*release_stream_encoder)(void *context, forebay_anthropic_stream_encoder *encoder);
    /** Frees a lookup answer, NULL or one never filled doing nothing. */
    void (*release_model_lookup)(void *context, forebay_anthropic_model_lookup_answer *answer);
    /** Frees a rate-limit reply, NULL or one never filled doing nothing. */
    void (*release_reply)(void *context, forebay_anthropic_reply_answer *answer);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
    /**
     * What a request is, as the proxy routes it, the method compared ignoring case and the path with its query cut
     * off: a GET to `/v1/models` or `/v1/models/` is MODEL_LIST; a GET to `/v1/models/<id>` is MODEL_LOOKUP with the
     * id. Every other path is read as an upstream may read it, its escapes decoded once, a backslash as a slash and
     * empty and `.` segments left out: a POST to `/v1/messages` is MESSAGES and one to `/v1/messages/count_tokens`
     * COUNT_TOKENS. OTHER_PROMPT is anything below `/v1/messages/batches`; every request with a body, and every one
     * but a GET, HEAD, OPTIONS or DELETE, to whatever path; and a request with a query other than `beta=true` to a path that holds a segment
     * `messages` or `complete`, climbs with `..`, is escaped twice or does not begin with a slash. Anything else is
     * PASS_THROUGH. Every kind carries the key headers routing's pass_through takes as its `placeholder_key_headers`. MALFORMED, naming the member, for a
     * NULL or empty `method` and a NULL `path`.
     */
    spisor_status (*route_request)(void *context, const forebay_anthropic_route_argument *argument,
                                   forebay_anthropic_route_answer *answer, spisor_refusal *refusal);
    /** Frees a route answer, NULL or one never filled doing nothing. */
    void (*release_route)(void *context, forebay_anthropic_route_answer *answer);
    /**
     * When an upstream reply's limit resets, the one reading of it every consumer shares. A header value, after
     * trimming ASCII whitespace, matching `+?[0-9]+(.[0-9]+)?` (the dot a literal one) and above zero is that many
     * seconds; anything else, an exponent, a sign `-` and an empty value among it, is no value. The reset is the latest
     * of `anthropic-ratelimit-unified-5h-reset` and `anthropic-ratelimit-unified-reset`, each epoch seconds, times 1000
     * and truncated; with neither, `now` plus `retry-after` times 1000 and truncated; with none, `has_reset_at` 0. A
     * fraction is read in decimal, exactly, so its milliseconds are its first three digits. A header whose
     * milliseconds, or a `retry-after` whose sum with `now`, is past 2^53 is no value. MALFORMED, naming the member,
     * for a NULL `headers` beside a count, a pair with no name or no value and a `now` that is not an exact number.
     */
    spisor_status (*reset_time)(void *context, const forebay_anthropic_reset_argument *argument,
                                forebay_anthropic_reset_answer *answer, spisor_refusal *refusal);
    /**
     * The `{"input_tokens":<n>}` body of a `/v1/messages/count_tokens` request in `bytes`, whose headers it does not
     * read, as a 200 `application/json` reply. It is an estimate from the text alone, made to come out high, since the
     * tokenizer of a model is its vendor's: a word counts a token for every three small or two capital letters, every
     * digit and sign one, a character of several bytes one fewer than its bytes, every value what its JSON adds, a
     * request with tools 600 more, a picture 4800 and a document a token for each character of its base64. A document
     * named by a URL or a file id counts as one picture, since its size is not in the request. MALFORMED, naming the
     * member, for bytes that are no JSON object. Release with `release_body`.
     */
    spisor_status (*estimate_tokens)(void *context, const forebay_anthropic_body_argument *argument,
                                     forebay_anthropic_body_answer *answer, spisor_refusal *refusal);
    /**
     * A request's body for the application's own service, without the thinking other providers left in its conversation,
     * since that service refuses a thinking block it did not sign.
     *
     * What `shares_conversation` does makes them tellable: a provider's answer is written with each signature, and the data
     * of redacted thinking, behind the mark `forebay:`, and with a tool id that holds more than letters, digits, `_` and `-`
     * as `forebay-` and its bytes in hex, which decode_request turns back. Thinking without a signature gets the mark
     * alone, in a stream by a frame of its own before the block ends, and is read back with an empty signature.
     * decode_request also leaves out a thinking block with a signature and no mark, as only the service that signed it can
     * read it. Here a thinking block of an assistant's message goes when its signature is marked, one of redacted thinking
     * when its data is, a text when it is a line a notice of `step` had the user told, and a message that held nothing else
     * goes with them, each with the comma it no longer needs. Every other byte stays as it was, thinking nobody signed or
     * marked too.
     *
     * Nothing at all is cut when the body is not read for sure: bytes that are no JSON, a compressed body among them, JSON
     * nested deeper than 256, a record this looks into that holds a name with an escape or a name it looks for twice, and a
     * conversation that would be left without a message.
     */
    spisor_status (*own_service_body)(void *context, const forebay_anthropic_body_argument *argument,
                                      forebay_anthropic_own_body_answer *answer, spisor_refusal *refusal);
    void (*release_own_service_body)(void *context, forebay_anthropic_own_body_answer *answer);
    /**
     * The models a prompt names: `params.model` of each of its `requests`, as a batch holds them, or else its own `model`.
     * None for a body that is no JSON object and for one of whose requests one names no model.
     */
    spisor_status (*prompt_models)(void *context, const forebay_anthropic_body_argument *argument,
                                   forebay_anthropic_prompt_models_answer *answer, spisor_refusal *refusal);
    void (*release_prompt_models)(void *context, forebay_anthropic_prompt_models_answer *answer);
} forebay_anthropic_definition;

/** The static forebay_anthropic_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_anthropic_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif

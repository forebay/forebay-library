#ifndef FOREBAY_PUBLIC_ROUTING_H
#define FOREBAY_PUBLIC_ROUTING_H

/**
 * @file
 * forebay-library's service `forebay.flow.0`: the proxy's decisions, from whether a request is admitted, through which
 * provider and model serve it, to what to do when one fails. Every decision reads only its argument, apart from a
 * catalog and a notice ledger, the state routing keeps, which the host opens and hands back. A size-prefixed struct is
 * read only up to its `size`; an array element has no size, and changes only with the declaration's version. Text the
 * caller hands in is NUL-terminated UTF-8 borrowed for the call; what an answer or a refusal points at is the
 * provider's until the release for its kind. An array is `count` elements at its pointer, which may be NULL only when
 * `count` is 0. In a list of `forebay_pair`, headers, a later pair with a name already given replaces the earlier one.
 */

#include <stddef.h>
#include <stdint.h>

#include "forebay/definition.h"
#include "forebay/listing.h"
#include "forebay/pair.h"
#include "forebay/reply.h"
#include "spisor/status.h"
#include "spisor/value.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * One target a model-map slot is served by. A provider's model: `name` its display name, NULL in an argument for the model
 * id, and `derived` 1 when no one chose it. With `provider`, `model` and `name` NULL it is the application's own service on
 * the login the application itself sends, which answers the model asked for and no other.
 */
typedef struct forebay_assignment {
    const char *provider;
    const char *model;
    const char *name;
    uint32_t derived;
} forebay_assignment;

/** One slot of the model map, such as `large`: its chain of assignments, best first. */
typedef struct forebay_slot {
    const char *slot;
    const forebay_assignment *chain;
    size_t count;
} forebay_slot;

/**
 * One provider's models in catalog order, and its ranking of model ids, best first, when `has_ranking` is 1; without
 * one its catalog order ranks them. `default_model` is the id the provider names its default, NULL for none. `provider` holds
 * no `:` and no `/`, since a full id is `<provider>:<model>`.
 */
typedef struct forebay_catalog_provider {
    const char *provider;
    const forebay_catalog_model *models;
    size_t model_count;
    uint32_t has_ranking;
    const char *const *ranking;
    size_t ranking_count;
    const char *default_model;
} forebay_catalog_provider;

/**
 * The profile members routing reads. The tier members say how a model id names its tier: `tier_regex`, with one
 * group, over `tier_source_provider`'s ranked ids, sorted by `tier_order`, else `tier_fallback`. A NULL pattern is
 * one the profile does not declare; a profile declaring no `tier_regex` has every model tierless, its tiers
 * `tier_fallback` alone, so a profile with none of either derives only the default slot and lists every model as its
 * provider offers it. `tier_source_provider` and the two tier lists are the tier members a decision may require.
 * `default_context` and `default_output` are the token limits of a model whose catalog entry gives none. First shape
 * ends at `unserved_model_pattern`.
 */
typedef struct forebay_routing_profile {
    uint32_t size;
    const char *tier_source_provider;
    const char *const *tier_order;
    size_t tier_order_count;
    const char *const *tier_fallback;
    size_t tier_fallback_count;
    const char *tier_regex;
    const char *native_model_pattern;
    const char *unserved_model_pattern;
    uint64_t default_context;
    uint64_t default_output;
} forebay_routing_profile;

/**
 * The tiers of a profile over a catalog; the tier members of `profile` are required. First shape ends at
 * `provider_count`.
 */
typedef struct forebay_tiers_argument {
    uint32_t size;
    const forebay_routing_profile *profile;
    const forebay_catalog_provider *providers;
    size_t provider_count;
} forebay_tiers_argument;

/** The tiers, best first. First shape ends at `storage`. */
typedef struct forebay_tiers_answer {
    uint32_t size;
    const char *const *tiers;
    size_t count;
    void *storage;
} forebay_tiers_answer;

/**
 * The model map of a profile: what `settings`, the user's settings record, chose under `routing.modelMap`; the tier members
 * of `profile` are required. Every stored slot is kept, one no tier names too, and is found whatever the case of its letters,
 * with every target in the user's order, one the catalog does not offer too: no other model ever stands in for it, and none is
 * picked for a slot because its id holds the slot's name. The catalog gives the targets their names. A slot stored with the application's own login, `{"ownLogin":
 * true}`, keeps it where it stands. The default slot, when none is stored, is a copy of the first filled one, in which the own login stays
 * only when it comes first: whoever put it behind a provider allowed it for that model and no other. First shape ends at
 * `provider_count`.
 */
typedef struct forebay_model_map_argument {
    uint32_t size;
    const forebay_routing_profile *profile;
    const spisor_value *settings;
    const forebay_catalog_provider *providers;
    size_t provider_count;
} forebay_model_map_argument;

/**
 * Every slot, and in `healed` those the user set nothing for that are served by what they chose for another. First shape ends at
 * `storage`.
 */
typedef struct forebay_model_map_answer {
    uint32_t size;
    const forebay_slot *slots;
    size_t slot_count;
    const char *const *healed;
    size_t healed_count;
    void *storage;
} forebay_model_map_answer;

/**
 * The chain that serves `requested_model`. An id that `native_model_pattern` matches, or that is the name of a slot or of a
 * tier in `tier_order` or `tier_fallback`, is one the
 * application asks by itself: the filled slot whose name it contains whatever the case serves it, the longest name first, else
 * `default`. Any other was picked by the user: that model itself, with the targets behind it in the first slot of theirs that
 * holds it, and an empty chain once nobody offers it and no slot holds it. A full id, `<provider>:<model>`, is always such a
 * pick and means that provider's model alone, with the targets the user put behind it, whatever other model or name of the
 * application's reads the same: an id is one when what stands before its first colon names a provider that answered, left or
 * stands in a slot, or may name one that has not answered. An own id that two providers offer and no slot holds, or that two
 * slots hold at different providers, answers an empty chain: of two that offer it `step` then asks the one that served it last, and
 * without such a one, or for two slots, it refuses it naming the ids to pick from.
 * First shape ends at `requested_model`.
 */
typedef struct forebay_resolve_argument {
    uint32_t size;
    const forebay_routing_profile *profile;
    const forebay_slot *slots;
    size_t slot_count;
    const forebay_catalog_provider *providers;
    size_t provider_count;
    const char *requested_model;
} forebay_resolve_argument;

/** What a resolve noticed. Append-only: a published value keeps its number. */
typedef enum forebay_resolve_notice {
    /** No longer raised: a model nobody offers is switched to no other. */
    FOREBAY_MODEL_SWITCHED = 1,
    /** What the user chose for another name answers one they chose nothing for. */
    FOREBAY_HEALED = 2
} forebay_resolve_notice;

/**
 * The chain, best first, and the notices it raised, FOREBAY_HEALED alone. First shape ends
 * at `storage`.
 */
typedef struct forebay_resolve_answer {
    uint32_t size;
    const forebay_assignment *chain;
    size_t chain_count;
    const uint32_t *notices;
    size_t notice_count;
    void *storage;
} forebay_resolve_answer;

/**
 * The models an application lists over a catalog, with the profile's default limits for a model that gives none;
 * the tier members of `profile` are not read. First shape ends at `catalog_count`.
 */
typedef struct forebay_model_entries_argument {
    uint32_t size;
    const forebay_routing_profile *profile;
    const forebay_catalog_provider *catalog;
    size_t catalog_count;
} forebay_model_entries_argument;

/** Whose model an entry is: the provider's name and the id it serves the model by. */
typedef struct forebay_model_source {
    const char *provider;
    const char *model;
} forebay_model_source;

/**
 * Every model the catalog serves, in catalog order, each once for a provider's name, with `id` what the application asks
 * for it by, and `entry_sources` whose model it is at the same index. The id is the model's own while one provider offers
 * it. Once a second does, each is listed under its full id, `<provider>:<model>`, and named `<name> (<provider>)`, and so is
 * a model whose own id begins with the name of a provider of the catalog and a colon, in `catalog_read` also of one that left. `resolve` and `step` understand a full id whether it is listed or not.
 * `name` is the catalog's, or the model's id when the catalog names none, and each limit the model's, else the profile's
 * default, present when its `has_` flag is 1. First shape ends at `storage`.
 */
typedef struct forebay_model_entries_answer {
    uint32_t size;
    const forebay_catalog_model *entries;
    size_t entry_count;
    const forebay_model_source *entry_sources;
    size_t entry_source_count;
    void *storage;
} forebay_model_entries_answer;

/**
 * An upstream response's status and headers at `now`, and the retry an earlier reply named when
 * `has_retry_after` is 1. First shape ends at `retry_after_milliseconds`.
 */
typedef struct forebay_outcome_argument {
    uint32_t size;
    uint32_t status;
    const forebay_pair *headers;
    size_t header_count;
    double now;
    uint32_t has_retry_after;
    double retry_after_milliseconds;
} forebay_outcome_argument;

/**
 * Whether the response limited the rate, and until when when `has_reset_at` is 1. It owns nothing. First shape ends
 * at `reset_at`.
 */
typedef struct forebay_outcome_answer {
    uint32_t size;
    uint32_t rate_limited;
    uint32_t has_reset_at;
    double reset_at;
} forebay_outcome_answer;

/**
 * One request's way along its chain, the provider's own: never changed once answered, so it may be handed back more
 * than once and from any thread. Freed by `release_walk` only after every step it was handed to has returned.
 */
typedef struct forebay_walk forebay_walk;

/** What a host tells of the entry a walk last called. Append-only: a published value keeps its number. */
typedef enum forebay_report_kind {
    FOREBAY_REPORT_RESPONSE = 1,
    FOREBAY_REPORT_STREAMED = 2,
    FOREBAY_REPORT_STREAM_FAILED = 3,
    FOREBAY_REPORT_THROWN = 4,
    FOREBAY_REPORT_FAILURE = 5,
    /**
     * The host did not call the provider, as the user switched it off meanwhile, it stopped, or two plugins of its name offer
     * the model; `message` says which, as the beginning of a sentence.
     */
    FOREBAY_REPORT_UNASKED = 6,
    /** The answer to FOREBAY_STEP_LIST_ACCOUNTS, and to nothing else. */
    FOREBAY_REPORT_ACCOUNTS = 7,
    /** The host waited as FOREBAY_STEP_WAIT asked, and nothing else. */
    FOREBAY_REPORT_WAITED = 8
} forebay_report_kind;

/**
 * How an entry went and what it carries: `after_bytes` 1 when a stream failed after bytes went out, `message` (NULL for
 * none) for a throw, a failed stream or an entry not asked, and the upstream `status`, 0 for none or an HTTP status from 100 to 599, and
 * `headers` for a failure at `now`, milliseconds since 1970, which an answer names too as the time its provider served the model, whose `message` is its body as the provider answered it. A 401 is a refused key and a 403 a
 * refused request, whose reason the body gives; a provider whose vendor says otherwise answers the status that is meant.
 * First shape ends at `now`. A failure names the provider's `account` it happened on, NULL when the provider named none, and a
 * report of accounts carries the `accounts` in the order the user has them asked, none for a provider that could not list them.
 * `plugin` is what a forebay_planned_provider calls the provider that was called while it has not told its name, NULL for no
 * such id.
 */
typedef struct forebay_report {
    uint32_t size;
    /** A forebay_report_kind. */
    uint32_t kind;
    uint32_t after_bytes;
    const char *message;
    uint32_t status;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t has_retry_after;
    double retry_after_milliseconds;
    double now;
    const char *account;
    const forebay_provider_account *accounts;
    size_t account_count;
    const char *plugin;
} forebay_report;

/** What a request asks for, as a route answered it. Append-only: a published value keeps its number. */
typedef enum forebay_operation {
    FOREBAY_OPERATION_MESSAGE = 1,
    /** How many tokens a message would take. */
    FOREBAY_OPERATION_COUNT_TOKENS = 2,
    /** A request that carries a prompt and that no provider takes, such as a batch. */
    FOREBAY_OPERATION_OTHER_PROMPT = 3,
    /** A request the proxy answers itself, no provider taking it: a listing of models, or a body it cannot read. */
    FOREBAY_OPERATION_ANSWERED_HERE = 4
} forebay_operation;

/**
 * One provider the session was to run, as the host that runs it tells: its `id`, whether it is serving, whether it is
 * not yet but may be without anybody doing something, whether it was enabled only after the session began, which runs it
 * from the next one on, whether the user switched it off although it runs, so that nothing new is sent to it, `is_unwanted`
 * whether the user has it switched off or removed by now, whatever became of it, so that no model waits for it, and
 * `reason`, one line for the user on how it stands. Appended to by no later version.
 */
typedef struct forebay_planned_provider {
    const char *id;
    uint32_t is_serving;
    uint32_t is_awaited;
    uint32_t is_next_session;
    uint32_t is_switched_off;
    uint32_t is_unwanted;
    const char *reason;
} forebay_planned_provider;

/**
 * Every provider the session was to run, none for a session without one, or, when that cannot be told, `unknown`, why
 * not, with what the user can do about it in `unknown_fix`, NULL for nothing known; both NULL otherwise. First shape ends
 * at `unknown_fix`.
 */
typedef struct forebay_session_plan {
    uint32_t size;
    const forebay_planned_provider *providers;
    size_t provider_count;
    const char *unknown;
    const char *unknown_fix;
} forebay_session_plan;

/**
 * What a step needs to send a request to the application's own service: the request's `headers` as the application sent
 * them, with the placeholder and the names of the headers a key is carried in as pass_through takes them, from which it
 * tells whether the application sent a login of its own and which it keeps nowhere; `now`, epoch milliseconds; `rest_until`,
 * when `has_rest_until` is 1, the time an answer to a step for the same model gave last; and, for
 * FOREBAY_OPERATION_OTHER_PROMPT, the `models` the request names, each once, and whether it came with a body. For a login the
 * service refuses, `refused_at` is when a step last answered `is_login_refused` to this login, or to another one in the
 * same window, which this one may have renewed, 0 for never or since the window had an answer that was none,
 * `is_refused_login` whether it was this login, and `sign_in` what the user does in the application to sign in again, as
 * `type /login`, in one line and without the end of a sentence in it. `login` is what a sentence calls that login after
 * `your`, NULL for `own login`. First shape ends at `sign_in`.
 */
typedef struct forebay_own_service {
    uint32_t size;
    const forebay_pair *headers;
    size_t header_count;
    const char *placeholder_authorization;
    const char *const *placeholder_key_headers;
    size_t placeholder_key_header_count;
    double now;
    uint32_t has_rest_until;
    double rest_until;
    const char *const *models;
    size_t model_count;
    uint32_t has_body;
    double refused_at;
    uint32_t is_refused_login;
    const char *sign_in;
    const char *login;
} forebay_own_service;

/**
 * Who served each model last, the library's from servers_open until release_servers. It may be used from any thread at once.
 */
typedef struct forebay_servers forebay_servers;

/**
 * The provider that answered `model` last, `plugin` what the report called its plugin, NULL for one it named none for, and `at` the
 * report's `now`. `is_unread` is 1 when the step that chose it had a record whose file was never read, so that a choice in the file
 * goes before it.
 */
typedef struct forebay_server {
    const char *model;
    const char *provider;
    const char *plugin;
    double at;
    uint32_t is_unread;
} forebay_server;

/**
 * A first step when `walk` is NULL, which reads everything up to `settings_file` and `operation`: `model` the model
 * asked for, NULL when the request names none, `pass_through` 1 to send it upstream undecoded whatever the session
 * holds, for a request that carries no prompt, `slots` as a catalog_read answered them, its `$routing.` ones among
 * them, and `operation`, a message for 0 and for an argument whose size ends before it. A later step hands back the
 * walk an answer gave and the `report` of how its entry went, with `profile`, `slots` and `catalog` as a catalog_read answers
 * them then, read again after the entry failed: the walk goes on along the chain the map holds now, so a target the user took out
 * meanwhile gets nothing and one they put in may be asked, each target once for a request. A target whose provider is among
 * `providers` but does not list the model in `catalog` is never called; with nobody after it the reply names it. Refresh models answered with a walk,
 * as after a 410, is followed by a later step of `refreshed` 1 and no `report`. `settings_file` is the file a user edits the model map in,
 * NULL when it is in none meant for that, as the interface `interface_command` opens then stands alone. First shape ends
 * at `report`.
 *
 * A request goes upstream only when the user mapped no model and the session has no provider: none runs, none is
 * offered without having answered, none left since the catalog was opened, and `session` is known to hold none but such
 * as are enabled for the next one. Before a step would send one there, and before it refuses a model nothing serves, it
 * answers ask session when `session` is NULL, so that a request which is served costs its host no look at the session.
 * In every other session a model no running
 * provider serves is answered 503 with a reply naming the provider and every way out, one that has not answered as not
 * having, after one refresh; every request is answered 503 while the stored map cannot be read; a count of tokens is
 * the caller's to estimate, when the model is served; what the proxy answers itself is its own to answer; and any other
 * prompt is refused as an invalid request. While a round is open that asks a provider which has never answered, a model
 * is served at once only when no other answer could change by whom: by the slot the user filled, every provider of its
 * chain running, or as itself; for any other the step answers refresh models once, which waits for the round. It does so for
 * every model while `slots` hold `$routing.ahead`.
 *
 * While `slots` hold `$routing.unchosen`, empty, and `own_service` is set, the application's own service answers, whoever runs,
 * and no provider is called: a message and a count of a model `native_model_pattern` matches, another prompt whose every model it
 * matches, and what the proxy else answers itself. Without a login in `own_service` nothing is sent, and a prompt is refused
 * saying that no model is chosen. While that slot says why the choice cannot be told, or `$routing.unreadable` is held, every
 * prompt is refused, but in a session of no provider at all, whose own service it can alone be meant for. A request already on its way
 * to a provider never goes on to that service because the user chose nothing meanwhile, and a reply that ends it carries
 * `x-should-retry: false`, as the client repeating it would send it as one nothing is chosen for.
 *
 * The application's own service is asked besides only as the target a chain names, with `own_service` set, a login in it and
 * a model `native_model_pattern` matches; else that target is passed over, and is refused when no other is left. A 401
 * is its client's first, which can renew the login and ask again; one for a login refused before, or within a minute of a refusal,
 * lets the walk go on. It lets the walk go on too when it answers 402, 403, 429, 502, 503, 504 or 529 or is reported as thrown, and only while a
 * later entry's provider runs and offers its model; while it rests it is passed over then too. A provider's failure with one of those statuses, or 410 for a
 * model it no longer offers, lets the walk go on in the same way, with a notice for a refused key, while a later entry can answer; any other one is the client's.
 * Once a request, a limit that ends within five seconds is waited out and the same account asked again, unless the map no
 * longer holds the target by then.
 * Before that, a 401, 402, 403 or 429 on an account the provider named has the step answer list accounts, once for the entry, and then
 * call the same provider on the next available one in the order they were reported, each once at most, so only the last failure of
 * them all lets the walk go on. When one of them is limited, the entry counts as limited until the first of those ends. A count of its model's tokens is its own, one it
 * fails estimated; a lookup, FOREBAY_OPERATION_ANSWERED_HERE with a `model`, passes through when it is that model's first
 * target; another prompt passes through when the chain of every model it names holds it, and one without a body when any does.
 */
typedef struct forebay_step_argument {
    uint32_t size;
    const char *const *providers;
    size_t provider_count;
    const forebay_walk *walk;
    const forebay_routing_profile *profile;
    const forebay_slot *slots;
    size_t slot_count;
    const forebay_catalog_provider *catalog;
    size_t catalog_count;
    const char *model;
    uint32_t pass_through;
    uint32_t refreshed;
    const char *interface_command;
    const char *settings_file;
    const forebay_report *report;
    /** A forebay_operation, or 0. */
    uint32_t operation;
    /**
     * Who last answered each model asked for by an id no slot holds and that names no provider, as `servers_open` answered it, handed
     * to every step: a step reads it and adds what it learns, and touches no disk. Of several providers that offer the model that one is
     * asked while it is among `providers`. While it is in `session` alone, and not switched off, a message for the model is refused
     * naming both and not sent to the one that offers the same id. NULL to know nobody, also when `size` ends before it.
     */
    forebay_servers *servers;
    /** The session's providers as they stand now, NULL while they were not asked for; also NULL when `size` ends before it. */
    const forebay_session_plan *session;
    /** NULL for a host that cannot send to the application's own service; also NULL when `size` ends before it. */
    const forebay_own_service *own_service;
    /**
     * How the user picks another model in the application, as `with` goes on, such as a command of it; NULL for its own list
     * of models, also when `size` ends before it.
     */
    const char *pick_model;
    /**
     * 1 when the user may name a model by an id the application's own list does not hold, as by typing it: only then a text names a
     * full id that is not listed as a way out. 0 when `size` ends before it.
     */
    uint32_t takes_model_id;
    /**
     * 1 once the host waited for `servers` as FOREBAY_STEP_READ_SERVERS asks, or will not: the step then goes by what the record knows,
     * and marks what it learns as `is_unread` when the file was not read. 0 when `size` ends before it.
     */
    uint32_t servers_awaited;
} forebay_step_argument;

/** What the caller does next. Append-only: a published value keeps its number. */
typedef enum forebay_step_kind {
    FOREBAY_STEP_PASS_THROUGH = 1,
    FOREBAY_STEP_REFRESH_MODELS = 2,
    FOREBAY_STEP_CALL_PROVIDER = 3,
    FOREBAY_STEP_REPLY = 4,
    FOREBAY_STEP_END_STREAM = 5,
    FOREBAY_STEP_DONE = 6,
    /** Answer the count of tokens with an estimate, as anthropic's estimate_tokens; the step's log says it is one. */
    FOREBAY_STEP_ESTIMATE_TOKENS = 7,
    /** Answer the request itself, as it came with FOREBAY_OPERATION_ANSWERED_HERE. */
    FOREBAY_STEP_ANSWER_HERE = 8,
    /** Ask the host which providers this session was to run and make the same first step again with `session` set. */
    FOREBAY_STEP_ASK_SESSION = 9,
    /**
     * Send the request to the application's own service as pass_through answers it. An answer with a status below 400 goes to
     * the client as it comes and is reported as a response; any other is held back and reported as a failure with its
     * headers and the wait until its limit resets, and a service that cannot be reached as thrown.
     */
    FOREBAY_STEP_CALL_OWN_SERVICE = 10,
    /** Hand the client the answer of the application's own service that was held back, as it came. */
    FOREBAY_STEP_ANSWER_OWN_SERVICE = 11,
    /** Ask `provider` for its accounts for `model` and report them as FOREBAY_REPORT_ACCOUNTS. */
    FOREBAY_STEP_LIST_ACCOUNTS = 12,
    /**
     * Wait `wait_milliseconds`, and up to half a second more by chance, so that many who wait for one account do not ask it at
     * once; then report FOREBAY_REPORT_WAITED. Nothing is reported, and nobody asked, once the client went away.
     */
    FOREBAY_STEP_WAIT = 13,
    /**
     * Have keep_servers read the file of `servers` and make the same first step again with `servers_awaited` 1, read or not: whom the
     * model goes to depends on what the file says, and it was never read.
     */
    FOREBAY_STEP_READ_SERVERS = 14
} forebay_step_kind;

/** A log line's level. Append-only: a published value keeps its number. */
typedef enum forebay_log_level {
    FOREBAY_LOG_INFO = 1,
    FOREBAY_LOG_WARN = 2
} forebay_log_level;

/** One line for the proxy's log. */
typedef struct forebay_log_line {
    /** A forebay_log_level. */
    uint32_t level;
    const char *message;
} forebay_log_line;

/**
 * What a notice tells the user. Append-only: a published value keeps its number, and the first two are
 * forebay_resolve_notice's.
 */
typedef enum forebay_notice_kind {
    FOREBAY_NOTICE_MODEL_SWITCHED = 1,
    FOREBAY_NOTICE_HEALED = 2,
    FOREBAY_NOTICE_FALLBACK = 3,
    FOREBAY_NOTICE_RATE_LIMITED = 4,
    /**
     * A model the user mapped to none goes to another provider than the one that served it before, as `servers` says: told with
     * the step that calls the one provider there is, else once the first entry answered. A host may write it before that answer as
     * it does FOREBAY_NOTICE_LOGIN_REFUSED.
     */
    FOREBAY_NOTICE_PROVIDER_CHANGED = 5,
    /**
     * The application's own service refuses the user's login, so another entry answers. A host may write its text as a
     * block of its own before the answer: anthropic's decode_request and own_service_body leave it out of the conversation.
     */
    FOREBAY_NOTICE_LOGIN_REFUSED = 6,
    /** An entry's provider answered 401, so another entry answers. A host may write it as the one above. */
    FOREBAY_NOTICE_KEY_REFUSED = 7,
    /**
     * The chain holds the application's own login, which the asking window was opened without, so another entry answers in it. A
     * host may write it as the ones above.
     */
    FOREBAY_NOTICE_LOGIN_MISSING = 8,
    /**
     * A provider answers a model asked for by its own id while another, which failed or is silent, has not said whether it offers
     * the model too: the text names who answers and, where `takes_model_id` is set, the full id that keeps it there. A host may
     * write it as the ones above.
     */
    FOREBAY_NOTICE_PROVIDER_UNSURE = 9
} forebay_notice_kind;

/**
 * One thing an application may show its user about a request: `model` the one the request asked for, empty when it
 * named none, and `text` one plain sentence saying what happened.
 */
typedef struct forebay_notice {
    /** A forebay_notice_kind. */
    uint32_t kind;
    const char *model;
    const char *text;
} forebay_notice;

/**
 * What a step answers. Call provider fills `provider` and `model`, as list accounts does, and, in an answer whose size reaches it, the
 * `account` to serve the request on, NULL for the provider's own pick. Reply fills `reply_kind`: a proxy or API error its
 * `status` and `message`, with `x-should-retry: false` in `headers` when only the user can end what is wrong, since a
 * client repeats a 503 for over a minute without a word, a provider failure its `status` and the `headers` to forward, whose `retry-after` is the wait
 * its report named, in whole seconds rounded up, when that is above 0, a rate limit those headers and, when
 * `has_reset_at` is 1, `reset_at`. End stream fills `error_type` and `message`. `walk` is set when the step
 * expects a report, and is the caller's to hand back and to release apart from this answer. First shape ends at
 * `storage`. In an answer whose size reaches `output`, call provider also fills the model's output limit, present when
 * `has_output` is 1: its catalog entry's, else the profile's `default_output` when the first step's profile reaches it.
 * A request naming no maximum takes it, since a format such as Anthropic's requires one. In an answer whose size
 * reaches `notice_count`, `notices` are what this step has its user told, in the order raised: that the default serves a name
 * nobody set a model for, raised by a first step acting on what it resolved and never by one answering refresh models, and
 * only when the model serving is not the one asked for; a fallback when an entry after the
 * first served; and a rate limit when the request is refused as rate limited. In an answer whose size reaches `closes_connection`,
 * `rest_until` is, when `has_rest_until` is 1, the time until which the application's own service is limited for the model asked
 * for, epoch milliseconds, which the host hands back in `own_service` with every later request for it. `is_login_refused` is 1
 * once that service refused the login of a message. `closes_connection` is 1 for a call that stands in for a provider
 * which does not run or no longer offers the model: the host then ends the connection with the answer, as a provider that is late joins only while nobody
 * is connected. In a session with that service in its map call provider also fills `most_output`, when `has_most_output` is 1: the model's output
 * limit or a quarter of its context, whichever is less, down to which a larger maximum is lowered, since the application
 * named it for the model of its own it asked for.
 */
typedef struct forebay_step_answer {
    uint32_t size;
    /** A forebay_step_kind. */
    uint32_t kind;
    const char *provider;
    const char *model;
    /** A forebay_reply_kind. */
    uint32_t reply_kind;
    uint32_t status;
    const char *message;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t has_reset_at;
    double reset_at;
    const char *error_type;
    const forebay_log_line *log;
    size_t log_count;
    forebay_walk *walk;
    void *storage;
    uint32_t has_output;
    uint64_t output;
    const forebay_notice *notices;
    size_t notice_count;
    uint32_t has_rest_until;
    double rest_until;
    uint32_t has_most_output;
    uint64_t most_output;
    uint32_t is_login_refused;
    uint32_t closes_connection;
    const char *account;
    /** What wait asks for, 0 in every other step. */
    double wait_milliseconds;
    /** What this step learned and put in the argument's `servers`, for `keep_servers` to write; NULL for nothing. */
    const forebay_server *learned;
} forebay_step_answer;

/**
 * The proxy's fixed limits: a request larger than `max_request_bytes` is answered with the too large reply, of
 * `too_large_reply_kind`, `too_large_status` and `too_large_message`, static text. `models_budget_milliseconds`,
 * `rederive_interval_milliseconds` and `refresh_every_milliseconds` are the numbers a catalog decides with; a host
 * reads the budget and every timer's due time from the catalog's answers. It owns nothing. First shape ends at
 * `refresh_every_milliseconds`.
 */
typedef struct forebay_limits_answer {
    uint32_t size;
    uint64_t max_request_bytes;
    uint32_t too_large_status;
    const char *too_large_message;
    uint64_t models_budget_milliseconds;
    uint64_t rederive_interval_milliseconds;
    uint64_t refresh_every_milliseconds;
    /** A forebay_reply_kind. */
    uint32_t too_large_reply_kind;
} forebay_limits_answer;

/**
 * The catalog a host keeps of its providers' models, the library's from catalog_open until release_catalog: its
 * rounds of asks, each implementation's last answer, the model map derived over them and the entries listed from
 * them. It is used by one thread at a time. An event that answers anything but OK leaves it as it was, so the same
 * event may be reported again.
 */
typedef struct forebay_catalog forebay_catalog;

/** What a host reports to its catalog. Append-only: a published value keeps its number. */
typedef enum forebay_catalog_event_kind {
    FOREBAY_CATALOG_READ = 1,
    FOREBAY_CATALOG_NO_MODEL = 2,
    FOREBAY_CATALOG_ANSWERED = 3,
    FOREBAY_CATALOG_TIMER = 4,
    FOREBAY_CATALOG_MODEL_GONE = 5
} forebay_catalog_event_kind;

/** What a catalog timer does when it fires. Append-only: a published value keeps its number. */
typedef enum forebay_catalog_timer_kind {
    FOREBAY_CATALOG_ROUND_CLOSE = 1,
    FOREBAY_CATALOG_PERIOD = 2
} forebay_catalog_timer_kind;

/** What a host does with a timer. Append-only: a published value keeps its number. */
typedef enum forebay_catalog_timer_change {
    FOREBAY_CATALOG_SET = 1,
    FOREBAY_CATALOG_CLEAR = 2
} forebay_catalog_timer_change;

/**
 * One timer to set, replacing any of the same `kind` and `round`, due at `due`, epoch milliseconds, or to clear. A
 * round close timer names its round, from 1; the period timer names round 0.
 */
typedef struct forebay_catalog_timer {
    /** A forebay_catalog_timer_change. */
    uint32_t change;
    /** A forebay_catalog_timer_kind. */
    uint32_t kind;
    uint64_t round;
    double due;
} forebay_catalog_timer;

/**
 * A new catalog at `now`, epoch milliseconds, deriving its model map as `model_map` does with `profile`, whose tier
 * members are required, and `settings`, the user's settings record, both copied. First shape ends at `settings`.
 */
typedef struct forebay_catalog_open_argument {
    uint32_t size;
    double now;
    const forebay_routing_profile *profile;
    const spisor_value *settings;
} forebay_catalog_open_argument;

/**
 * The catalog, the caller's to hand to every event and read and to release apart from this answer, and the timer to
 * set, the period of `limits`' `refresh_every_milliseconds`. First shape ends at `storage`.
 */
typedef struct forebay_catalog_open_answer {
    uint32_t size;
    forebay_catalog *catalog;
    const forebay_catalog_timer *timers;
    size_t timer_count;
    void *storage;
} forebay_catalog_open_answer;

/**
 * One event of `catalog` at `now`, epoch milliseconds. READ: a request wants the catalog, sent by every request before
 * it reads. NO_MODEL: a step answered FOREBAY_STEP_REFRESH_MODELS. MODEL_GONE: a provider answered 410, so what it offered is
 * no more, and it is reported before the step that reads that answer. All three carry `implementations`, the host's ordered
 * list of the implementations it offers, each named once by a text the host chooses. ANSWERED: the ask of
 * `implementation` in `round` settled, with `models`, its answer, or with `failed` 1 and its `message`. TIMER: the
 * `timer` of `round` fired, a period timer carrying `implementations` too. A READ may carry `settings`, the user's settings
 * record as it is now, NULL for no news: one that differs from the last starts a round, and the model map is derived from
 * it. One no map can be derived from is passed over with a warning while an earlier map stands. `settings_unread` says,
 * with what to do about it, why the settings as they are now cannot be read, NULL when they can: those read before then
 * hold, but are not taken for ones in which the user chose nothing. First shape ends at `timer`.
 */
typedef struct forebay_catalog_event_argument {
    uint32_t size;
    forebay_catalog *catalog;
    /** A forebay_catalog_event_kind. */
    uint32_t kind;
    double now;
    const char *const *implementations;
    size_t implementation_count;
    uint64_t round;
    const char *implementation;
    const forebay_catalog_provider *models;
    uint32_t failed;
    const char *message;
    /** A forebay_catalog_timer_kind. */
    uint32_t timer;
    const spisor_value *settings;
    const char *settings_unread;
} forebay_catalog_event_argument;

/**
 * What to do about the event. `asks`: ask each of these implementations, reporting each answer with `ask_round`, which
 * is set whenever a round starts, within `budget_milliseconds`. `timers`: the timers to set or clear, in order.
 * `wait_round`: the round a READ or NO_MODEL waits on, 0 when it reads the catalog now. `released`: the rounds this
 * event closed, in order, the closing round last and before it every round it superseded while they were open,
 * whether or not a request waits on any of them; a request waiting on one reads the catalog now. `log` the lines to
 * write. First shape ends at `storage`.
 */
typedef struct forebay_catalog_event_answer {
    uint32_t size;
    uint64_t wait_round;
    uint64_t ask_round;
    const char *const *asks;
    size_t ask_count;
    uint64_t budget_milliseconds;
    const forebay_catalog_timer *timers;
    size_t timer_count;
    const uint64_t *released;
    size_t released_count;
    const forebay_log_line *log;
    size_t log_count;
    void *storage;
} forebay_catalog_event_answer;

/** The catalog to read. First shape ends at `catalog`. */
typedef struct forebay_catalog_read_argument {
    uint32_t size;
    const forebay_catalog *catalog;
} forebay_catalog_read_argument;

/**
 * The catalog as it stands: every implementation the latest round asked that has an answer kept, in that round's
 * order, beside its answer at the same index of `providers`, the catalog a step reads; the model map last derived,
 * after it the slots a step reads to tell what the session holds: `$routing.gone` once a provider left, of the models it
 * had listed, `$routing.unanswered` while one offered has never answered or none was asked for, its one assignment's
 * `model` `asking` while an open round waits for it, `late` while its answer is due though the round closed, and `silent` once each such was first asked 10 seconds or more before the
 * latest event, `$routing.ahead`, empty, while the round a changed map started is open and the map names a model that a
 * provider has not listed so far, as one added a moment ago, `$routing.unchosen` while the user has chosen no model, empty, or
 * with one assignment whose `model` says why that cannot be told for sure, and `$routing.unreadable` while no map could be derived, its one assignment's `model` saying why; and the
 * entries `model_entries` lists over those providers, with `entry_sources` as it answers them. `served_entries` are those entries, in that order, for an application
 * that counts with the limits it is told of the model it asks for: each limit is the smallest of the providers' models the
 * map sends that id to. One nobody stated, or 0, counts as the profile's default, and as unknown where that is 0 or absent;
 * one of a provider that left as it last stated it, and one its provider is there without offering for nothing. First shape ends at `storage`.
 */
typedef struct forebay_catalog_read_answer {
    uint32_t size;
    const char *const *implementations;
    size_t implementation_count;
    const forebay_catalog_provider *providers;
    size_t provider_count;
    const forebay_slot *slots;
    size_t slot_count;
    const forebay_catalog_model *entries;
    size_t entry_count;
    const forebay_model_source *entry_sources;
    size_t entry_source_count;
    void *storage;
    const forebay_catalog_model *served_entries;
    size_t served_entry_count;
} forebay_catalog_read_answer;

/**
 * A ledger of the notices a host showed its user, the library's from notices_open until release_notices, so a notice
 * of one kind for one model is shown at most once a minute. It may be asked from any thread at once.
 */
typedef struct forebay_notices forebay_notices;

/**
 * Whether `notices` is to show a notice of `kind` for `model`, the model a step's notice names, at `now`, milliseconds
 * on the caller's clock, since the library reads none. First shape ends at `now`.
 */
typedef struct forebay_notice_due_argument {
    uint32_t size;
    forebay_notices *notices;
    /** A forebay_notice_kind. */
    uint32_t kind;
    const char *model;
    double now;
} forebay_notice_due_argument;

/** `due` 1 when the notice is to be shown, and then recorded as shown at `now`, else 0. First shape ends at `due`. */
typedef struct forebay_notice_due_answer {
    uint32_t size;
    uint32_t due;
} forebay_notice_due_answer;

/**
 * A request to send upstream undecoded, `method` as the client wrote it, with the placeholder authorization a client
 * sent. The placeholder never goes upstream: an `authorization` header equal to `placeholder_authorization` exactly is dropped, and so is a header
 * named in `placeholder_key_headers` (compared ignoring case), the names the client's protocol carries a key in, equal
 * either to that whole value, as a client given the whole placeholder as its key sends it, or to the key it carries,
 * the text after a leading `Bearer ` (the scheme compared ignoring case), as a client given the bare key sends it. An
 * argument whose `size` ends before `placeholder_key_header_count` names no such header. First shape ends at
 * `placeholder_authorization`.
 */
typedef struct forebay_pass_through_argument {
    uint32_t size;
    const char *upstream;
    const char *url;
    const forebay_pair *headers;
    size_t header_count;
    const char *method;
    const char *placeholder_authorization;
    const char *const *placeholder_key_headers;
    size_t placeholder_key_header_count;
} forebay_pass_through_argument;

/**
 * The upstream URL and the headers to send it. `secret_headers` are the ones that carry a credential: `authorization`, `cookie` and
 * those named in `placeholder_key_headers`. `headers` holds none of them, so whoever sends the request can keep them out of every
 * log and error text and from any other host. No `content-length` and no `transfer-encoding` is answered: the sender knows the bytes
 * it sends and says their length itself. `sends_body` is 1 when the body goes with the request, and 0 for a GET or a HEAD, whose
 * content means nothing to a server (RFC 9110, 9.3): it is then sent without the body the client gave it, and without a length.
 * First shape ends at `storage`.
 */
typedef struct forebay_pass_through_answer {
    uint32_t size;
    const char *target;
    const forebay_pair *headers;
    size_t header_count;
    const forebay_pair *secret_headers;
    size_t secret_header_count;
    uint32_t sends_body;
    void *storage;
} forebay_pass_through_answer;

/** An upstream reply's headers, and whether its body was rewritten. First shape ends at `rewritten`. */
typedef struct forebay_reply_headers_argument {
    uint32_t size;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t rewritten;
} forebay_reply_headers_argument;

/** The headers fit to send the client. First shape ends at `storage`. */
typedef struct forebay_reply_headers_answer {
    uint32_t size;
    const forebay_pair *headers;
    size_t header_count;
    void *storage;
} forebay_reply_headers_answer;

/**
 * An upstream reply, of which the headers named in `names` (compared ignoring case) are to be kept in `record_file`, an absolute path
 * only this record is written to, for `kept_headers` to read. No other header is kept, and a name that carries a credential is refused.
 * `status` is the reply's, `now` when it came, in milliseconds since 1970. `door` is a text the caller drew at random as it started,
 * and `login` a number of its own that goes up with each request sent on another login than the request before: the two tell apart
 * whose figures they are, and tell nobody whose login it is. First shape ends at `login`.
 */
typedef struct forebay_keep_headers_argument {
    uint32_t size;
    const char *record_file;
    const char *const *names;
    size_t name_count;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t status;
    double now;
    const char *door;
    uint32_t login;
} forebay_keep_headers_argument;

/** Why nothing could be kept, a sentence for a log, NULL when nothing went wrong. First shape ends at `storage`. */
typedef struct forebay_keep_headers_answer {
    uint32_t size;
    const char *unkept;
    void *storage;
} forebay_keep_headers_answer;

/**
 * The record to keep, its file, an absolute path in a folder that outlives a session, and `now` in milliseconds since 1970. First shape
 * ends at `now`.
 */
typedef struct forebay_keep_servers_argument {
    uint32_t size;
    forebay_servers *servers;
    const char *record_file;
    double now;
} forebay_keep_servers_argument;

/**
 * `unkept` is why the file could not be read or written, a sentence for a log, NULL when nothing went wrong, and `is_read` 1 once this call
 * or one before it could read the file, a missing one too: until then the record is empty. First shape ends at `storage`.
 */
typedef struct forebay_keep_servers_answer {
    uint32_t size;
    const char *unkept;
    uint32_t is_read;
    void *storage;
} forebay_keep_servers_answer;

/** The file `keep_headers` keeps its record in, an absolute path. First shape ends at `record_file`. */
typedef struct forebay_kept_headers_argument {
    uint32_t size;
    const char *record_file;
} forebay_kept_headers_argument;

/** What a kept value is. Append-only: a published value keeps its number. */
typedef enum forebay_kept_form {
    /** Neither a number nor other JSON, so nothing can be said from it. */
    FOREBAY_KEPT_UNREADABLE = 0,
    FOREBAY_KEPT_NUMBER = 1,
    /** JSON that is no number, whole in `text`. */
    FOREBAY_KEPT_JSON = 2
} forebay_kept_form;

/**
 * One kept header: its name as the caller of `keep_headers` spelled it, its value as it came, when the last reply that carried it came,
 * in milliseconds since 1970 and up to a minute too early, and `number` for one that is a number.
 */
typedef struct forebay_kept_header {
    const char *name;
    const char *text;
    double kept_at;
    double number;
    /** What the value is (forebay_kept_form). */
    uint32_t form;
} forebay_kept_header;

/** What a record tells. Append-only: a published value keeps its number. */
typedef enum forebay_kept_state {
    /** No reply has carried a named header yet, or none has on the login in use now. */
    FOREBAY_KEPT_NOTHING_KNOWN = 0,
    FOREBAY_KEPT_KNOWN = 1,
    /** The file is there and cannot be read, is damaged, or a newer version wrote it. */
    FOREBAY_KEPT_RECORD_UNREADABLE = 2
} forebay_kept_state;

/**
 * What the record tells and, when that is known, every kept header, at least one, in the order they were first kept. They are all of one login, the one whose reply came last. First shape ends at `storage`.
 */
typedef struct forebay_kept_headers_answer {
    uint32_t size;
    /** What the record tells (forebay_kept_state). */
    uint32_t state;
    const forebay_kept_header *headers;
    size_t header_count;
    void *storage;
} forebay_kept_headers_answer;

/**
 * A request as it arrives at the proxy listening on `port`, from 1 to 65535. With `secret` the path has to begin with it as
 * its first part, which the address the proxy's own application was handed does; NULL asks for none. `earlier_secrets` are
 * those of sessions before. First shape ends at `port`.
 */
typedef struct forebay_arrival_argument {
    uint32_t size;
    const char *path;
    const forebay_pair *headers;
    size_t header_count;
    uint32_t port;
    const char *secret;
    const char *const *earlier_secrets;
    size_t earlier_secret_count;
} forebay_arrival_argument;

/** What an arrival is. Append-only: a published value keeps its number. */
typedef enum forebay_arrival_kind {
    FOREBAY_ARRIVAL_ROUTE = 1,
    FOREBAY_ARRIVAL_HEALTH = 2,
    FOREBAY_ARRIVAL_REFUSE = 3
} forebay_arrival_kind;

/**
 * Route carries the `path` to read in place of the one that arrived, without the secret; health a `status`, and a
 * `content_type` and `body` that are static text; refuse a reply of `reply_kind`, `status` and `message`, and `is_stranger` 1
 * with a `notice` when the secret was missing or another, but for an earlier one, whose window is told to be closed. `headers` go
 * out with a refusal. No answer holds the secret or anything of the path refused, and a
 * host logs neither. First shape ends at `storage`.
 */
typedef struct forebay_arrival_answer {
    uint32_t size;
    /** A forebay_arrival_kind. */
    uint32_t kind;
    uint32_t status;
    const char *content_type;
    const char *body;
    /** A forebay_reply_kind. */
    uint32_t reply_kind;
    const char *message;
    void *storage;
    const char *path;
    uint32_t is_stranger;
    /** What a host may tell the user, once, as FOREBAY_NOTICE_KEY_REFUSED; static text. */
    const char *notice;
    const forebay_pair *headers;
    size_t header_count;
} forebay_arrival_answer;

/**
 * Why the proxy could not listen on the port: `in_use` 1 when another listener holds it. First shape ends at
 * `detail`.
 */
typedef struct forebay_port_failure {
    uint32_t size;
    uint32_t in_use;
    const char *detail;
} forebay_port_failure;

/**
 * The `proxy.port` setting, any value, the command that opens the interface, which a refusal says to change it in, and the
 * failure listening on it, NULL for none.
 * First shape ends at `failure`.
 */
typedef struct forebay_port_argument {
    uint32_t size;
    const spisor_value *value;
    const char *interface_command;
    const forebay_port_failure *failure;
} forebay_port_argument;

/** The port and the address to listen on. First shape ends at `storage`. */
typedef struct forebay_port_answer {
    uint32_t size;
    uint32_t port;
    const char *address;
    void *storage;
} forebay_port_answer;

/** Why the proxy failed a request. Append-only: a published value keeps its number. */
typedef enum forebay_failure_reason {
    FOREBAY_UPSTREAM_UNREACHABLE = 1,
    FOREBAY_REQUEST_FAILED = 2
} forebay_failure_reason;

/** Why it failed, the `upstream` an unreachable one names, and the `detail`. First shape ends at `detail`. */
typedef struct forebay_failure_argument {
    uint32_t size;
    /** A forebay_failure_reason. */
    uint32_t reason;
    const char *upstream;
    const char *detail;
} forebay_failure_argument;

/** The reply to answer with and the lines to log. First shape ends at `storage`. */
typedef struct forebay_failure_answer {
    uint32_t size;
    /** A forebay_reply_kind. */
    uint32_t reply_kind;
    uint32_t status;
    const char *message;
    const forebay_log_line *log;
    size_t log_count;
    void *storage;
} forebay_failure_answer;

/**
 * The routing service. Every operation answers MALFORMED, before it allocates, for an argument or an answer absent
 * or short of its first shape, an answer that is not empty, a required text that is NULL, an array NULL beside a
 * nonzero count, or an enum value the header does not name; REFUSED, with the refusal saying what to repair; and
 * OUT_OF_MEMORY, with the answer empty. First shape ends at `release_refusal`.
 *
 * @revision 1
 */
typedef struct forebay_routing_definition {
    uint32_t size;
    void *context;
    /** REFUSED for a tier regex the matcher cannot run. */
    spisor_status (*tiers)(void *context, const forebay_tiers_argument *argument, forebay_tiers_answer *answer,
                           spisor_refusal *refusal);
    /**
     * REFUSED for a pattern the matcher cannot run and for a stored map of another shape or with a slot no id can be
     * matched to, naming the slot; MALFORMED for settings that are not a record.
     */
    spisor_status (*model_map)(void *context, const forebay_model_map_argument *argument,
                               forebay_model_map_answer *answer, spisor_refusal *refusal);
    /** REFUSED for a pattern the matcher cannot run. */
    spisor_status (*resolve)(void *context, const forebay_resolve_argument *argument, forebay_resolve_answer *answer,
                             spisor_refusal *refusal);
    spisor_status (*outcome)(void *context, const forebay_outcome_argument *argument, forebay_outcome_answer *answer,
                             spisor_refusal *refusal);
    /** The next thing to do for one request; REFUSED for a pattern the matcher cannot run. */
    spisor_status (*step)(void *context, const forebay_step_argument *argument, forebay_step_answer *answer,
                          spisor_refusal *refusal);
    /** The fixed limits; they read nothing. */
    spisor_status (*limits)(void *context, forebay_limits_answer *answer, spisor_refusal *refusal);
    /** REFUSED for an upstream or URL the request cannot be sent to. */
    spisor_status (*pass_through)(void *context, const forebay_pass_through_argument *argument,
                                  forebay_pass_through_answer *answer, spisor_refusal *refusal);
    spisor_status (*reply_headers)(void *context, const forebay_reply_headers_argument *argument,
                                   forebay_reply_headers_answer *answer, spisor_refusal *refusal);
    /** A request admitted only from the loopback address on the port, carrying no Origin. */
    spisor_status (*arrival)(void *context, const forebay_arrival_argument *argument, forebay_arrival_answer *answer,
                             spisor_refusal *refusal);
    /** REFUSED for a setting that is no port, or a port the proxy could not listen on, naming the settings file. */
    spisor_status (*port)(void *context, const forebay_port_argument *argument, forebay_port_answer *answer,
                          spisor_refusal *refusal);
    /** REFUSED for a failure routing has no reply for. */
    spisor_status (*failure)(void *context, const forebay_failure_argument *argument, forebay_failure_answer *answer,
                             spisor_refusal *refusal);
    void (*release_tiers_answer)(void *context, forebay_tiers_answer *answer);
    void (*release_model_map_answer)(void *context, forebay_model_map_answer *answer);
    void (*release_resolve_answer)(void *context, forebay_resolve_answer *answer);
    void (*release_step_answer)(void *context, forebay_step_answer *answer);
    void (*release_arrival_answer)(void *context, forebay_arrival_answer *answer);
    /** Frees a walk, NULL doing nothing; only after every step using it has returned, since a step reads it. */
    void (*release_walk)(void *context, forebay_walk *walk);
    void (*release_pass_through_answer)(void *context, forebay_pass_through_answer *answer);
    void (*release_reply_headers_answer)(void *context, forebay_reply_headers_answer *answer);
    void (*release_port_answer)(void *context, forebay_port_answer *answer);
    void (*release_failure_answer)(void *context, forebay_failure_answer *answer);
    void (*release_refusal)(void *context, spisor_refusal *refusal);
    /**
     * Every model the catalog serves, each with its id, name and limits as forebay_model_entries_answer says; a profile short of `default_output` gives no defaults.
     */
    spisor_status (*model_entries)(void *context, const forebay_model_entries_argument *argument,
                                   forebay_model_entries_answer *answer, spisor_refusal *refusal);
    void (*release_model_entries_answer)(void *context, forebay_model_entries_answer *answer);
    /**
     * A new catalog with no round started, no answer kept and no model map, and its period timer due `limits`'
     * `refresh_every_milliseconds` after `now`. MALFORMED for a `now` that is not finite, a profile short of its tier
     * members and settings that are not a record.
     */
    spisor_status (*catalog_open)(void *context, const forebay_catalog_open_argument *argument,
                                  forebay_catalog_open_answer *answer, spisor_refusal *refusal);
    /**
     * What a host does about an event of its catalog, which keeps the rounds, so the host keeps only the asks, the
     * timers and the requests waiting. A round asks every implementation offered at its start, but one that still owes
     * an earlier round its answer, asked less than 60 seconds ago, within `limits`' `models_budget_milliseconds`, the
     * round close timer's, and closes once every ask settled or that timer fired,
     * whichever is first; its close releases its waiting requests, and those of every round it superseded, in the same
     * answer. The model map is derived over the answers kept, in the round's order, as a round starts and at each
     * answer the latest round keeps, so a read never waits for it. A change always starts a new round:
     * a READ, a NO_MODEL or a period whose ordered list differs from the one the latest round asked, a reordering
     * included, since of two implementations of one provider's name the first tells of a model both offer, asks a new round whether or not
     * one is open, and an open round it supersedes has its timer cleared and its requests wait for the new one.
     * Otherwise a READ waits while a round is open and reads now when none is; a period and a MODEL_GONE ask again unless a round is
     * open; and a NO_MODEL waits while a round is open, reads now while the latest round began less than `limits`'
     * `rederive_interval_milliseconds` ago, and asks again otherwise. A period re-sets its own timer. A new round drops
     * the answers of every implementation no longer offered, whose models catalog_read answers as gone, and a round of
     * none, when it is the first or follows one that had some, warns that no provider is running. A failed ask keeps
     * that implementation's last models and warns `a provider answered no models: <message>`; an answer after its round
     * closed counts too, a failed one never. An answer of an older round counts while the latest one waits for that
     * implementation, unless a newer one of it is kept, so one that takes longer than the rounds are apart is still
     * heard; the ask of a newer round then still counts over it. Any other answer and the timer of an older round are
     * ignored, a failed answer still warned. A derivation `model_map` refuses, as
     * it then refuses each, leaves no map and warns once `the model map could not be derived, so every model is
     * refused: <detail>`. MALFORMED,
     * leaving the catalog as it was, for a NULL `catalog`, a `now` that is not finite, a kind the header does not name,
     * a list holding a NULL or one implementation twice, a round the catalog never started, a period timer naming a
     * round, an answer of the latest round from an implementation whose ask it does not wait on, a failed answer
     * without a message and models that are no complete catalog provider; of those last two the ask they name counts as
     * failed, so it is asked again after the usual pause. For an event answered anything but OK, which
     * leaves the catalog as it was but for that, the host logs the refusal and does one more thing by its kind: a READ or NO_MODEL's
     * request reads the catalog as it stands through `catalog_read`; a TIMER answered OUT_OF_MEMORY is reported again
     * at once with a fresh `now`, until it is answered otherwise or the catalog is released, since nothing else closes
     * its round or re-sets the period, while a TIMER answered MALFORMED or REFUSED is the host's misuse, only logged
     * and never reported again; an ANSWERED that carried models is reported once more as failed, with what refused
     * it as its `message`, since what refused it may stand before the library, and only logged when that is refused too.
     */
    spisor_status (*catalog_event)(void *context, const forebay_catalog_event_argument *argument,
                                   forebay_catalog_event_answer *answer, spisor_refusal *refusal);
    /** The catalog as it stands; MALFORMED for a NULL `catalog`. */
    spisor_status (*catalog_read)(void *context, const forebay_catalog_read_argument *argument,
                                  forebay_catalog_read_answer *answer, spisor_refusal *refusal);
    void (*release_catalog_open_answer)(void *context, forebay_catalog_open_answer *answer);
    void (*release_catalog_event_answer)(void *context, forebay_catalog_event_answer *answer);
    void (*release_catalog_read_answer)(void *context, forebay_catalog_read_answer *answer);
    /** Frees a catalog, NULL doing nothing; the host clears the timers it set. */
    void (*release_catalog)(void *context, forebay_catalog *catalog);
    /**
     * A new notice ledger that has recorded no notice.
     *
     * @param notices the consumer's empty handle, freed by `release_notices`. Required.
     * @return OK; MALFORMED for a NULL `notices` or one already holding a ledger.
     */
    spisor_status (*notices_open)(void *context, forebay_notices **notices, spisor_refusal *refusal);
    /**
     * Whether a notice is due, which it is unless the ledger recorded one of the same kind and model at `now` or less
     * than 60000 milliseconds before it; a record later than `now`, left by a clock that went back, does not count. A
     * due notice is recorded at `now`. It keeps at most 256 kinds and models, and to record another when full forgets
     * the one recorded earliest. MALFORMED for a NULL `notices` or `model`, a kind the header does not name and a `now`
     * that is not finite; OUT_OF_MEMORY, recording nothing, when a notice it would record cannot be kept; `due` is 0
     * unless the status is OK.
     */
    spisor_status (*notice_due)(void *context, const forebay_notice_due_argument *argument,
                                forebay_notice_due_answer *answer, spisor_refusal *refusal);
    /** Frees a ledger, NULL doing nothing; only after every notice_due using it has returned. */
    void (*release_notices)(void *context, forebay_notices *notices);
    /**
     * A new record of who served each model last that knows of nobody yet, for the steps of one running host.
     *
     * @param servers the consumer's empty handle, freed by `release_servers`. Required.
     * @return OK; MALFORMED for a NULL `servers` or one already holding a record; OUT_OF_MEMORY.
     */
    spisor_status (*servers_open)(void *context, forebay_servers **servers, spisor_refusal *refusal);
    /**
     * Writes what steps learned since the last call into the record's file, made with its folder when it is missing, and takes in what the
     * file says of every other model, as other hosts wrote it. A host calls it once before its first step, again when a
     * step answers FOREBAY_STEP_READ_SERVERS, and after each request. What was learned here goes before what the file says until it is written, so that
     * what could not be written is tried again by the next call. The newer of two choices stays, whichever is written last; a time in the
     * file may be a minute too early, and one more than ten minutes ahead of `now`, left by a clock that was set back, counts as unknown.
     * What a step chose before the file could be read never replaces a choice in it.
     * The file is locked, by `<record_file>.lock` and for a tenth of a second at most, only to change what it says.
     *
     * Steps may run meanwhile, on any thread. A file another program holds keeps a call for seconds, so a caller makes one call at a time
     * and lets no request wait for it for long. @blocking it waits for the disk.
     *
     * @return OK too when the file cannot be read or written, `unkept` then saying so and the record going on with what it knows;
     * MALFORMED for no `servers`, no `record_file` or a `now` that is no exact number; OUT_OF_MEMORY, nothing learned being lost.
     */
    spisor_status (*keep_servers)(void *context, const forebay_keep_servers_argument *argument,
                                  forebay_keep_servers_answer *answer, spisor_refusal *refusal);
    void (*release_keep_servers_answer)(void *context, forebay_keep_servers_answer *answer);
    /** Frees a record, NULL doing nothing; only after every step has returned and every keep_servers has at least begun to run. */
    void (*release_servers)(void *context, forebay_servers *servers);
    /**
     * Keeps the named headers of a reply, each in place of an older value of its own and none in place of a newer one. What was kept of
     * another login, or through another door, goes with the first reply that carries a named header, and with a good one (200 to 299) of
     * the same door on another login that carries none. The file is read each time and written only when a value changed or the time of
     * one is a minute old. It is replaced as a whole under its lock, `<record_file>.lock`, which is tried for a tenth of a second. A
     * record more than ten minutes ahead of `now`, left by a clock that was set back, counts as older.
     *
     * No reply has to wait for this: a caller hands the reply on first or meanwhile. A file another program holds keeps a call for seconds,
     * so a caller makes one call at a time. @blocking it waits for the disk.
     *
     * @return OK too when nothing could be kept, `unkept` then saying why; REFUSED, telling the name, for one that carries a credential
     * (`authorization`, `proxy-authorization`, `cookie`, `set-cookie`, `x-api-key`); MALFORMED for a text or a number that is missing
     * and pairs that are not whole; OUT_OF_MEMORY, the file then as it was.
     */
    spisor_status (*keep_headers)(void *context, const forebay_keep_headers_argument *argument,
                                  forebay_keep_headers_answer *answer, spisor_refusal *refusal);
    /**
     * What `keep_headers` keeps in a file, read without its lock and never written. Nothing is asked of anybody for it.
     *
     * @return OK for a file that is missing or unreadable too, which `state` tells; MALFORMED for no `record_file`; OUT_OF_MEMORY.
     */
    spisor_status (*kept_headers)(void *context, const forebay_kept_headers_argument *argument,
                                  forebay_kept_headers_answer *answer, spisor_refusal *refusal);
    void (*release_keep_headers_answer)(void *context, forebay_keep_headers_answer *answer);
    void (*release_kept_headers_answer)(void *context, forebay_kept_headers_answer *answer);
} forebay_routing_definition;

/** The static forebay_routing_definition, living until the library is unloaded. */
FOREBAY_DEFINITION_API const void *forebay_routing_definition_of(void);

#ifdef __cplusplus
}
#endif

#endif

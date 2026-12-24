#ifndef ROUTING_CATALOG_STATE_H
#define ROUTING_CATALOG_STATE_H

#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "forebay/routing.h"

/** One implementation's last answer, kept in a list the catalog owns, each node with its own storage chain. */
typedef struct catalog_kept {
    struct catalog_kept *next;
    const char *implementation;
    forebay_catalog_provider provider;
    void *storage;
} catalog_kept;

/**
 * What a round knows of one implementation it waits for: since when it was asked without a break, the last round that
 * asked it, when, and whether that ask is still out, the round of its answer kept, 0 for none, and whether this round
 * waits no more for it.
 */
typedef struct catalog_ask {
    double since;
    uint64_t round;
    double asked;
    int is_out;
    uint64_t answered;
    int is_settled;
} catalog_ask;

/** A round of asks: the implementations it waits for, in order, each with its ask, and whether it closed. */
typedef struct catalog_round {
    uint64_t id;
    double started;
    int closed;
    const char **implementations;
    catalog_ask *asks;
    size_t count;
    void *storage;
} catalog_round;

/**
 * @implNote Only the latest round is kept: an older one is either closed or superseded, and a superseded one's
 * requests wait for the latest's close, so the rounds waiting on it are always `first_waiting` up to the latest's id,
 * 0 for none.
 */
struct forebay_catalog {
    cJSON *profile;
    cJSON *settings;
    forebay_routing_profile defaults;
    catalog_kept *kept;
    /** The last answer of every provider that left, the latest first, each until one of its name answers again. */
    catalog_kept *gone;
    /** Whether a provider left that never answered, so no name of it is known. */
    int has_nameless_gone;
    catalog_round *round;
    uint64_t first_waiting;
    /** When the latest event was, as its host said. */
    double now;
    cJSON *map;
    /**
     * Why no map can be derived, a text, or NULL.
     *
     * @implNote A map is refused for the settings and the profile alone, and settings that would have it refused are never
     * taken over ones that gave a map.
     */
    cJSON *unreadable;
    /** Whether the round the settings started when they changed last is open, until which a model they name may be news. */
    int is_ahead;
    /** The names two implementations answered at once, a list, NULL for none so far. */
    cJSON *contested;
    /** Why the settings as they are now cannot be gone by, a text, while those held are earlier ones; NULL when they can. */
    cJSON *doubt;
    /** The settings passed over last, as no map can be derived from them, NULL for none, so they warn once. */
    cJSON *declined;
};

/** What an event does to the catalog, decided before anything is allocated. */
typedef struct catalog_plan {
    double now;
    int starts;
    int supersedes;
    int waits;
    int stores;
    /** An answer to the ask at `answered`: of the last round that asked it, or of the older `answered_round`. */
    int answers;
    size_t answered;
    uint64_t answered_round;
    int closes;
    int clears_close_timer;
    int derives;
    int warns_failure;
    int warns_none_runs;
    int sets_period;
    int takes_settings;
} catalog_plan;

/** What an event needs allocated before it changes the catalog; the commit takes each piece it holds. */
typedef struct catalog_prepared {
    catalog_round *round;
    catalog_kept *kept;
    cJSON *map;
    cJSON *unreadable;
    cJSON *settings;
    cJSON *declined;
    cJSON *contested;
    /** What the catalog's doubt becomes when has_doubt_news, NULL for none. */
    cJSON *doubt;
    int has_doubt_news;
} catalog_prepared;

/**
 * Decides an event the definition checked: OK with `plan` filled, or MALFORMED, with the refusal filled, for a round
 * the catalog never started, a period timer naming a round, or an answer the latest round does not wait on.
 */
spisor_status routing_catalog_decide(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                                     catalog_plan *plan, spisor_refusal *refusal);

/** Adds to the plan of a READ what settings that changed call for. */
void routing_catalog_decide_settings(const forebay_catalog *catalog, const forebay_catalog_event_argument *event,
                                     catalog_plan *plan);

/**
 * Settles the ask a malformed answer names as a failed one, when it is owed. Its round closes with the next answer it
 * waits for or at its timer, since a refused event answers no round as closed.
 */
void routing_catalog_settle_malformed(forebay_catalog *catalog, const forebay_catalog_event_argument *event);

/** The round the event starts or the latest one, which its plan acts on. */
const catalog_round *routing_catalog_acted_round(const forebay_catalog *catalog, const catalog_prepared *prepared);

/** A copy of `from` whose every text and array `*storage` owns; 0 when memory runs out. */
int routing_catalog_copy_provider(void **storage, const forebay_catalog_provider *from, forebay_catalog_provider *to);

/**
 * A new round after `previous`, NULL for the first, over the event's implementations, asking each but those that still
 * owe an earlier round an answer; NULL when memory runs out.
 */
catalog_round *routing_catalog_new_round(const catalog_round *previous, const forebay_catalog_event_argument *event);

void routing_catalog_free_round(catalog_round *round);

/** A new kept answer of `implementation`; NULL when memory runs out. */
catalog_kept *routing_catalog_new_kept(const char *implementation, const forebay_catalog_provider *provider);

void routing_catalog_free_kept(catalog_kept *kept);

/** Frees the answer and every one after it. */
void routing_catalog_free_list(catalog_kept *first);

/** The kept answer of `implementation`, `fresh` before the catalog's own when it is that implementation's. */
const catalog_kept *routing_catalog_kept_of(const forebay_catalog *catalog, const catalog_kept *fresh,
                                            const char *implementation);

/** Appends a warning line of `prefix` then `text` to `log`; 0 when memory runs out. */
int routing_catalog_warn(cJSON *log, const char *prefix, const char *text);

/**
 * Notes the name of the prepared answer in `prepared->contested`, with a warning in `log`, when another implementation still
 * offered answered it too, the first time; 0 when memory runs out.
 */
int routing_catalog_note_contested(const forebay_catalog *catalog, catalog_prepared *prepared, cJSON *log);

/**
 * The model map over the answers `round` would read with the prepared answer kept, into `prepared->map`; a derivation
 * `model_map` refuses leaves it NULL, puts why into `prepared->unreadable` and the first time appends its warning to
 * `log`. OK, or OUT_OF_MEMORY.
 */
spisor_status routing_catalog_derive(const forebay_catalog *catalog, const catalog_round *round,
                                     catalog_prepared *prepared, cJSON *log);

/** Takes what `prepared` holds into the catalog as `plan` says; it allocates nothing, so it cannot fail. */
void routing_catalog_commit(forebay_catalog *catalog, const catalog_plan *plan, catalog_prepared *prepared);

/** Fills the event's answer as `plan` says, the catalog not yet changed; 0 when memory runs out. */
int routing_catalog_fill_answer(const forebay_catalog *catalog, const catalog_plan *plan,
                                const forebay_catalog_event_argument *event, const catalog_prepared *prepared,
                                const cJSON *log, forebay_catalog_event_answer *answer);

/** Fills a read of the catalog as it stands; 0 when memory runs out. */
int routing_catalog_fill_read(const forebay_catalog *catalog, forebay_catalog_read_answer *answer);

#endif

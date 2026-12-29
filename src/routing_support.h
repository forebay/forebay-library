#ifndef ROUTING_SUPPORT_H
#define ROUTING_SUPPORT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "routing_pattern.h"
#include "service_support.h"

/** The model map slot a request falls back to when it names no other. */
#define ROUTING_DEFAULT_SLOT "default"

/** What the name of every slot routing keeps for itself begins with; none of them serves a request. */
#define ROUTING_RESERVED_SLOTS "$routing."

/** The slot of the models a provider listed before it left, held once one did. */
#define ROUTING_GONE_SLOT ROUTING_RESERVED_SLOTS "gone"

/** The slot held while a provider offered has never answered, empty or with one assignment saying more of it. */
#define ROUTING_UNANSWERED_SLOT ROUTING_RESERVED_SLOTS "unanswered"
/** What the unanswered slot's one assignment says: an open round asks for it, the round closed while its answer is still due, or it is past its wait. */
#define ROUTING_ASKING "asking"
#define ROUTING_LATE "late"
#define ROUTING_SILENT "silent"

/** The slot held, empty, while a changed map names a model no provider listed yet and the round it started is open. */
#define ROUTING_AHEAD_SLOT ROUTING_RESERVED_SLOTS "ahead"

/**
 * The slot held while the user has chosen no model: empty, or, while that cannot be told for sure, with one assignment whose
 * model says why. Only a host that sends to the application's own service goes by it.
 */
#define ROUTING_UNCHOSEN_SLOT ROUTING_RESERVED_SLOTS "unchosen"

/** The slot held while no model map could be derived, its one assignment's model saying why. */
#define ROUTING_UNREADABLE_SLOT ROUTING_RESERVED_SLOTS "unreadable"

/** The cause of a refusal; a NULL return with refused clear means memory ran out. */
typedef struct routing_refusal {
    int refused;
    char cause[320];
    const char *fix;
} routing_refusal;

/** The profile fields a function reads, borrowed from the argument. */
typedef struct routing_profile {
    const char *tier_source_provider;
    const cJSON *tier_order;
    const cJSON *tier_fallback;
    const char *tier_regex;
    const char *native_model_pattern;
    const char *unserved_model_pattern;
} routing_profile;

typedef enum routing_profile_need {
    NEEDS_TIERS = 1,
    NEEDS_NATIVE_PATTERN = 4,
    NEEDS_UNSERVED_PATTERN = 8,
    /** The two tier lists, which may be missing. */
    NEEDS_TIER_NAMES = 16
} routing_profile_need;

spisor_status routing_answer_refusal(const routing_refusal *refusal, service_reply *reply);

/** Validates the profile members named by need; on a problem answers 0 with the call already failed. */
int routing_read_profile(const cJSON *profile, int need, routing_profile *read, service_reply *reply,
                         spisor_status *status);

/** {provider, model, name, derived}, or NULL when memory runs out. */
cJSON *routing_assignment(const char *provider, const char *model, const char *name, int derived);

/** The application's own login as a target, {ownLogin: true, derived}, or NULL when memory runs out. */
cJSON *routing_own_login(int derived);

int routing_is_own_login(const cJSON *assignment);

/** Whether one of the chain's targets is the application's own login. */
int routing_holds_own_login(const cJSON *chain);

int routing_is_reserved_slot(const char *slot);

/** Whether the list of texts holds this one; an absent list holds none. */
int routing_is_listed(const cJSON *texts, const char *text);

/** One assignment becomes a chain of one, a list keeps its valid entries. */
cJSON *routing_normalize_chain(const cJSON *raw);

/** Every model of every provider in models.json shape, best first, without the ids the unserved pattern matches (NULL
 * serves all). */
cJSON *routing_catalog(const cJSON *models, const routing_pattern *unserved);

/** The ranking of one provider when it has one, else its model ids in catalog order. */
cJSON *routing_ranked_ids(const cJSON *provider_entry);

/**
 * Compiles source for a profile member, filling refusal when it uses anything the matcher lacks.
 * Answers NULL with refusal.refused set, or NULL with it clear when memory runs out.
 */
routing_pattern *routing_compile_profile_pattern(const char *member, const char *source, int group_required,
                                                 routing_refusal *refusal);

/**
 * Compiles the profile's unserved_model_pattern into *pattern, which stays NULL when the profile declares none.
 * Answers 0 with refusal filled, or with it clear when memory runs out.
 */
int routing_compile_unserved_pattern(const routing_profile *profile, routing_pattern **pattern,
                                     routing_refusal *refusal);

/** The exact key first, then the first key matching ignoring case, as the JavaScript Headers API reads; NULL when
 * absent or not a string. */
const char *routing_header(const cJSON *headers, const char *name);

/** Whether value is an integer from 1 to 65535. */
int routing_is_port(const cJSON *value);

/** The printf formatting of format, as a new string, or NULL when memory runs out. */
char *routing_formatted(const char *format, ...);

/**
 * The text on one line, each control character a blank, as every sentence for the user goes out; NULL when memory runs out.
 *
 * @implNote The names in it are a provider's and a model's own, and one with a line break would end the line it stands in.
 */
char *routing_on_one_line(const char *text);

/** routing_formatted over a va_list, which it leaves for the caller to end. */
char *routing_formatted_list(const char *format, va_list values);

#endif

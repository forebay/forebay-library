#ifndef ROUTING_STEP_ANSWER_H
#define ROUTING_STEP_ANSWER_H

#include "routing_step_walk.h"

/** {kind}, or NULL when memory runs out, as every builder here answers. */
cJSON *routing_kind_step(const char *kind);
cJSON *routing_reply_step(const char *kind, int status, const char *message);

/** A reply step the client is told not to repeat, since only the user can end what is wrong. */
cJSON *routing_final_reply_step(const char *kind, int status, const char *message);

cJSON *routing_end_stream_step(const char *message);
cJSON *routing_call_provider_step(const step_walk *walk);

/** Asks the entry's provider for its accounts. */
cJSON *routing_list_accounts_step(const step_walk *walk);

/**
 * A providerFailure reply for a failure report, carrying its headers fit to forward under a rewritten body, with
 * `retry-after` the wait the report names when it names one.
 */
cJSON *routing_provider_failure_step(const cJSON *failure);

/** A rateLimited reply carrying the walk's last limited headers and its latest reset. */
cJSON *routing_rate_limited_step(const step_walk *walk);

/**
 * {step, walk?, log, notices, restUntil?} with step consumed and the log and notices taken out of the walk; the walk goes
 * along when a report is expected.
 */
cJSON *routing_answer_of(step_walk *walk, cJSON *step, int expects_report);

#endif

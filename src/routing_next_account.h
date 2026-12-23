#ifndef ROUTING_NEXT_ACCOUNT_H
#define ROUTING_NEXT_ACCOUNT_H

#include "routing_step_walk.h"

/**
 * @file
 * Which of a provider's accounts a request goes to once the one it was served on failed: the next available one in the order
 * the provider lists them, each once at most.
 */

/** Whether a provider's answer with `status` is the fault of the account it was asked on, so another one may be served. */
int routing_is_account_fault(int status);

/** The account the report says it happened on, NULL when it names none. */
const char *routing_reported_account(const cJSON *report);

/** Moves the walk to the next account to ask; 0 when none is left, the walk then as it was. */
int routing_walk_next_account(step_walk *walk);

/** The account the walk asks, NULL while the provider picks. */
const char *routing_walk_account(const step_walk *walk);

/** The account the entry was last asked on, whoever picked it; NULL for an entry not asked yet or that named none. */
const char *routing_failed_account(const step_walk *walk);

/**
 * Gives the walk the accounts its provider listed. A limit among them counts as the entry's own, so what the client is told
 * at last is when the first of them ends.
 */
void routing_walk_take_accounts(step_walk *walk, const cJSON *accounts);

/** Forgets the accounts of the entry before. */
void routing_walk_leave_accounts(step_walk *walk);

#endif

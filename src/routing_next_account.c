#include "routing_next_account.h"

#include <string.h>

#define KEY_REFUSED 401
#define OUT_OF_CREDIT 402
#define NOT_ALLOWED 403
#define LIMITED 429

int routing_is_account_fault(int status) {
    return status == KEY_REFUSED || status == OUT_OF_CREDIT || status == NOT_ALLOWED || status == LIMITED;
}

static const char *id_of(const cJSON *account) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(account, "id"));
}

const char *routing_reported_account(const cJSON *report) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(report, "account"));
}

const char *routing_walk_account(const step_walk *walk) {
    return walk->account_index < 0 ? NULL : id_of(cJSON_GetArrayItem(walk->accounts, walk->account_index));
}

const char *routing_failed_account(const step_walk *walk) {
    const char *asked = routing_walk_account(walk);
    return asked == NULL ? walk->picked_account : asked;
}

/** Whether the request failed on the account before: on the provider's own pick, or on one listed further up. */
static int was_asked(const step_walk *walk, int index) {
    const char *id = id_of(cJSON_GetArrayItem(walk->accounts, index));
    if (strcmp(id, walk->picked_account) == 0) {
        return 1;
    }
    for (int before = 0; before < index; before++) {
        const cJSON *account = cJSON_GetArrayItem(walk->accounts, before);
        if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(account, "available")) && strcmp(id, id_of(account)) == 0) {
            return 1;
        }
    }
    return 0;
}

int routing_walk_next_account(step_walk *walk) {
    for (int index = walk->account_index + 1; index < cJSON_GetArraySize(walk->accounts); index++) {
        const cJSON *available = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(walk->accounts, index), "available");
        if (cJSON_IsTrue(available) && !was_asked(walk, index)) {
            walk->account_index = index;
            return 1;
        }
    }
    return 0;
}

void routing_walk_take_accounts(step_walk *walk, const cJSON *accounts) {
    static const cJSON no_headers = {.type = cJSON_Object};
    const cJSON *account = NULL;
    walk->accounts = accounts;
    walk->account_index = -1;
    cJSON_ArrayForEach(account, accounts) {
        const cJSON *available_at = cJSON_GetObjectItemCaseSensitive(account, "availableAt");
        if (available_at != NULL && !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(account, "available")) &&
            strcmp(id_of(account), walk->picked_account) != 0) {
            routing_walk_remember_entry_limit(walk, &no_headers, available_at->valuedouble);
        }
    }
}

void routing_walk_leave_accounts(step_walk *walk) {
    walk->accounts = NULL;
    walk->account_index = -1;
    walk->picked_account = NULL;
    walk->failed = NULL;
    walk->entry_limited_headers = NULL;
    walk->entry_limited_reset_at = 0;
}

#include "pages/declared.h"

#include <string.h>

const char *declared_text(const cJSON *json, const char *name) {
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(json, name);
    return cJSON_IsString(member) && member->valuestring[0] != '\0' ? member->valuestring : NULL;
}

int declared_is_set(const cJSON *json, const char *name) {
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, name));
}

int declared_has(const cJSON *json, const char *name, const char *text) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(json, name)) {
        if (cJSON_IsString(item) && strcmp(item->valuestring, text) == 0) {
            return 1;
        }
    }
    return 0;
}

const char *declared_name(const cJSON *manifest) {
    const char *name = declared_text(manifest, "displayName");
    const char *id = declared_text(manifest, "id");
    return name != NULL ? name : id != NULL ? id : "";
}

const cJSON *declared_action(const cJSON *manifest, const char *id) {
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(manifest, "actions"), id);
}

const cJSON *declared_listing(const cJSON *manifest) {
    const cJSON *action = NULL;
    cJSON_ArrayForEach(action, cJSON_GetObjectItemCaseSensitive(manifest, "actions")) {
        const char *answers = declared_text(action, "answers");
        if (answers != NULL && strcmp(answers, "items") == 0) {
            return action;
        }
    }
    return NULL;
}

const char *declared_label(const cJSON *action) {
    const char *label = declared_text(action, "label");
    return label != NULL ? label : action->string != NULL ? action->string : "";
}

int declared_is_for(const cJSON *action, const char *state) {
    return declared_text(action, "item") != NULL &&
           (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(action, "states")) == 0 ||
            (state != NULL && declared_has(action, "states", state)));
}

static const cJSON *with_id(const cJSON *list, const char *id) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        const char *its = declared_text(item, "id");
        if (its != NULL && strcmp(its, id) == 0) {
            return item;
        }
    }
    return NULL;
}

const cJSON *declared_ready(const cJSON *action, const char *id) {
    const cJSON *ready = cJSON_GetObjectItemCaseSensitive(action, "ready");
    return with_id(cJSON_GetObjectItemCaseSensitive(ready, "entries"), id);
}

const char *declared_added_by(const cJSON *action, const cJSON *entry) {
    const cJSON *setting = cJSON_GetObjectItemCaseSensitive(action, "setting");
    const cJSON *add = cJSON_GetObjectItemCaseSensitive(setting, "add");
    const cJSON *first = cJSON_IsObject(add) ? add->child : NULL;
    return cJSON_IsString(first)
               ? declared_text(cJSON_GetObjectItemCaseSensitive(entry, "input"), first->valuestring)
               : NULL;
}

int declared_leaves_open(const cJSON *entry, const char *input) {
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(entry, "input"), input) == NULL &&
           !declared_has(entry, "withoutInputs", input);
}

/** The first account from `entry` on, over whatever is none. */
static const cJSON *account_from(const cJSON *entry) {
    while (entry != NULL && !cJSON_IsObject(entry)) {
        entry = entry->next;
    }
    return entry;
}

const cJSON *declared_first_account(const cJSON *item) {
    const cJSON *accounts = cJSON_GetObjectItemCaseSensitive(item, "accounts");
    return cJSON_IsArray(accounts) ? account_from(accounts->child) : NULL;
}

const cJSON *declared_next_account(const cJSON *account) {
    return account_from(account->next);
}

const cJSON *declared_item(const cJSON *listing, const char *id) {
    return with_id(cJSON_GetObjectItemCaseSensitive(listing, "items"), id);
}

const cJSON *declared_account(const cJSON *item, const char *id) {
    return with_id(cJSON_GetObjectItemCaseSensitive(item, "accounts"), id);
}

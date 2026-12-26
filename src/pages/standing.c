#include "pages/standing.h"

#include <stdio.h>
#include <string.h>

#include "ascii_case.h"
#include "pages/declared.h"
#include "pages/job.h"

const char *standing_name(const cJSON *item) {
    const char *label = declared_text(item, "label");
    const char *id = declared_text(item, "id");
    return label != NULL ? label : id != NULL ? id : "";
}

static standing said_or(sheet *sheet, const cJSON *item, const char *otherwise, sheet_role role) {
    const char *said = declared_text(item, "said");
    return (standing){sheet_copy(sheet, said != NULL ? said : otherwise), role};
}

static standing limited(sheet *sheet, const pages_clock *clock, const cJSON *item) {
    const cJSON *until = cJSON_GetObjectItemCaseSensitive(item, "until");
    if (!cJSON_IsNumber(until)) {
        return (standing){"limited, nobody said until when", ROLE_WARNING};
    }
    const char *end = pages_until(sheet, clock, until->valuedouble);
    if (end != NULL) {
        return (standing){sheet_joined(sheet, "limited until ", end, NULL), ROLE_WARNING};
    }
    return until->valuedouble <= clock->now() ? (standing){"its limit is over", ROLE_SUCCESS}
                                              : (standing){"limited, nobody said until when", ROLE_WARNING};
}

standing standing_of_item(sheet *sheet, const pages_clock *clock, const cJSON *item) {
    const char *state = declared_text(item, "state");
    if (state == NULL) {
        return said_or(sheet, item, "its plugin does not say how it stands", ROLE_MUTED);
    }
    if (strcmp(state, "ready") == 0) {
        return said_or(sheet, item, "added", ROLE_SUCCESS);
    }
    if (strcmp(state, "limited") == 0) {
        return limited(sheet, clock, item);
    }
    if (strcmp(state, "paused") == 0) {
        return (standing){"paused", ROLE_MUTED};
    }
    if (strcmp(state, "problem") == 0) {
        return said_or(sheet, item, "needs attention", ROLE_DANGER);
    }
    if (strcmp(state, "unused") == 0) {
        return said_or(sheet, item, "not used", ROLE_MUTED);
    }
    return said_or(sheet, item, state, ROLE_TEXT);
}

static int stands_as(const cJSON *item, const char *state) {
    const char *its = declared_text(item, "state");
    return its != NULL && strcmp(its, state) == 0;
}

standing standing_of_item_in_full(sheet *sheet, const pages_clock *clock, const cJSON *item) {
    const char *said = declared_text(item, "said");
    if (!stands_as(item, "paused") || said == NULL) {
        return standing_of_item(sheet, clock, item);
    }
    const char *beginning = ascii_starts_with_ignoring_case(said, "paused") ? "" : "paused: ";
    return (standing){sheet_joined(sheet, beginning, said, NULL), ROLE_MUTED};
}

int standing_is_in_own_words(const cJSON *item) {
    return declared_text(item, "said") != NULL && !stands_as(item, "limited") && !stands_as(item, "paused");
}

standing standing_of_item_in_short(sheet *sheet, const pages_clock *clock, const cJSON *item) {
    const cJSON *until = cJSON_GetObjectItemCaseSensitive(item, "until");
    if (!stands_as(item, "limited")) {
        return standing_of_item(sheet, clock, item);
    }
    const char *end = cJSON_IsNumber(until) ? pages_until_in_short(sheet, clock, until->valuedouble) : NULL;
    if (end != NULL) {
        return (standing){sheet_joined(sheet, "until ", end, NULL), ROLE_WARNING};
    }
    int is_over = cJSON_IsNumber(until) && until->valuedouble <= clock->now();
    return is_over ? (standing){"limit over", ROLE_SUCCESS} : (standing){"limited", ROLE_WARNING};
}

credential_words credential_of_item(const cJSON *item) {
    static const struct {
        const char *word;
        credential_words words;
    } KNOWN[] = {{"key", {"saved", "key saved", ROLE_MUTED}},
                 {"login", {"signed in", "signed in", ROLE_MUTED}},
                 {"none", {"none", "no key", ROLE_MUTED}},
                 {"missing", {"missing", "a key or sign-in is missing", ROLE_DANGER}}};
    const char *word = declared_text(item, "credential");
    for (size_t index = 0; word != NULL && index < sizeof KNOWN / sizeof *KNOWN; index++) {
        if (strcmp(KNOWN[index].word, word) == 0) {
            return KNOWN[index].words;
        }
    }
    return (credential_words){NULL, NULL, ROLE_MUTED};
}

static standing counted(sheet *sheet, const cJSON *items) {
    char text[96];
    const cJSON *item = NULL;
    int count = 0;
    int limited_count = 0;
    int problem_count = 0;
    cJSON_ArrayForEach(item, items) {
        count++;
        limited_count += stands_as(item, "limited");
        problem_count += stands_as(item, "problem");
    }
    if (count == 0) {
        return (standing){"on, nothing added yet", ROLE_MUTED};
    }
    if (problem_count > 0) {
        snprintf(text, sizeof text, "%d of %d %s attention", problem_count, count, problem_count == 1 ? "needs" : "need");
        return (standing){sheet_copy(sheet, text), ROLE_DANGER};
    }
    if (limited_count > 0) {
        snprintf(text, sizeof text, "%d of %d limited", limited_count, count);
        return (standing){sheet_copy(sheet, text), ROLE_WARNING};
    }
    snprintf(text, sizeof text, "on, %d added", count);
    return (standing){sheet_copy(sheet, text), ROLE_TEXT};
}

static standing standing_of_asking(const pages_job *asking) {
    if (asking->is_late && asking->is_stopped) {
        return (standing){"stopping to ask again", ROLE_WARNING};
    }
    return asking->is_late ? (standing){"no answer, r asks again", ROLE_WARNING} : (standing){"asking", ROLE_MUTED};
}

standing standing_of_connector(sheet *sheet, const connector *each) {
    if (declared_listing(each->manifest) == NULL) {
        return (standing){"on, and lists nothing", ROLE_MUTED};
    }
    if (each->asking != NULL) {
        return standing_of_asking(each->asking);
    }
    if (each->state == LISTING_FAILED) {
        const char *why = each->failure == NULL ? "memory ran out" : each->failure;
        return (standing){sheet_joined(sheet, "does not answer: ", why, NULL), ROLE_DANGER};
    }
    return each->state == LISTING_NONE ? (standing){"not asked yet", ROLE_MUTED}
                                       : counted(sheet, cJSON_GetObjectItemCaseSensitive(each->listing, "items"));
}

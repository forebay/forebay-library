#include "support.h"

#include "allocation_failure.h"
#include "forebay/routing.h"
#include "naula/json.h"
#include "spisor/definition.h"
#include "spisor/lock.h"
#include "threads.h"

/**
 * @file
 * The record of the headers a caller names: what a reply puts into it, what it leaves, whose it is and what a reader is told, each
 * read back in one text as `<name>=<value>@<time>:<form>`, a number's form being the number itself.
 */

#define DOOR "door-one"
#define OTHER_DOOR "door-two"
#define NOON 1000000000.0
#define MINUTE 60000.0
#define USED "x-share-used"
#define RESET "x-share-reset"
#define SHARES "x-shares"
#define WRITERS 6
#define WRITES 40

static const char *const NAMES[] = {USED, RESET, SHARES};

static char told[4096];

/** A reply with at most four headers, on the login numbered `login` of `door`. */
typedef struct reply {
    double now;
    forebay_pair headers[4];
    const char *door;
    uint32_t login;
    uint32_t status;
} reply;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

static forebay_keep_headers_argument argument_of(const char *file, const reply *came) {
    forebay_keep_headers_argument argument = SPISOR_INIT(forebay_keep_headers_argument);
    argument.record_file = file;
    argument.names = NAMES;
    argument.name_count = sizeof NAMES / sizeof *NAMES;
    argument.headers = came->headers;
    while (argument.header_count < 4 && came->headers[argument.header_count].name != NULL) {
        argument.header_count++;
    }
    argument.status = came->status == 0 ? 200 : came->status;
    argument.now = came->now;
    argument.door = came->door;
    argument.login = came->login;
    return argument;
}

/** Keeps a reply's headers and leaves in `told` why they were not, empty when nothing went wrong. */
static spisor_status keep(const char *file, reply came) {
    forebay_keep_headers_argument argument = argument_of(file, &came);
    forebay_keep_headers_answer answer = SPISOR_INIT(forebay_keep_headers_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = routing()->keep_headers(NULL, &argument, &answer, &refusal);
    snprintf(told, sizeof told, "%s", answer.unkept == NULL ? "" : answer.unkept);
    routing()->release_keep_headers_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
    return status;
}

static void tell_header(const forebay_kept_header *header) {
    size_t length = strlen(told);
    snprintf(told + length, sizeof told - length, "%s%s=%s@%.0f:", length == 0 ? "" : " ", header->name, header->text, header->kept_at - NOON);
    length = strlen(told);
    if (header->form == FOREBAY_KEPT_NUMBER) {
        snprintf(told + length, sizeof told - length, "%g", header->number);
    } else {
        snprintf(told + length, sizeof told - length, "%s", header->form == FOREBAY_KEPT_JSON ? "json" : "unreadable");
    }
}

static const char *kept(const char *file) {
    forebay_kept_headers_argument argument = SPISOR_INIT(forebay_kept_headers_argument);
    forebay_kept_headers_answer answer = SPISOR_INIT(forebay_kept_headers_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    argument.record_file = file;
    spisor_status status = routing()->kept_headers(NULL, &argument, &answer, &refusal);
    told[0] = '\0';
    if (status != SPISOR_OK || answer.state != FOREBAY_KEPT_KNOWN) {
        snprintf(told, sizeof told, "%s", status != SPISOR_OK ? "failed" : answer.state == FOREBAY_KEPT_NOTHING_KNOWN ? "nothing" : "damaged");
    }
    for (size_t index = 0; index < answer.header_count; index++) {
        tell_header(&answer.headers[index]);
    }
    routing()->release_kept_headers_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
    return told;
}

static void expect_text(const char *label, const char *expected, const char *actual) {
    if (strcmp(expected, actual) != 0) {
        support_failf(label, "expected \"%s\", got \"%s\"", expected, actual);
    }
}

static void expect_kept(const char *label, const char *file, const char *expected) {
    expect_text(label, expected, kept(file));
}

static void expect_quietly_kept(const char *label, const char *file, reply came) {
    if (keep(file, came) != SPISOR_OK || told[0] != '\0') {
        support_failf(label, "not kept: \"%s\"", told);
    }
}

/** A record's path in a folder of its own that is not there yet, freed with free. */
static char *fresh_file(void) {
    char *folder = support_scratch();
    char *file = support_join3(folder, "own", "record.json");
    free(folder);
    return file;
}

static void check_what_is_kept(void) {
    char *file = fresh_file();
    expect_kept("no reply yet", file, "nothing");
    expect_quietly_kept("a reply without a named header", file, (reply){NOON, {{"x-request", "r1"}}, DOOR, 1, 0});
    expect_kept("a reply without a named header", file, "nothing");
    const reply mixed = {NOON, {{"X-Share-Used", "0.42"}, {"set-cookie", "sess-secret"}, {"x-account", "acc-7"}, {SHARES, "{\"a\":{\"used\":1}}"}},
                         DOOR, 1, 0};
    expect_quietly_kept("a reply", file, mixed);
    expect_kept("the named ones alone", file, USED "=0.42@0:0.42 " SHARES "={\"a\":{\"used\":1}}@0:json");
    char *text = support_read_text(file);
    if (text == NULL || strstr(text, "sess-secret") != NULL || strstr(text, "acc-7") != NULL || strstr(text, "x-request") != NULL) {
        support_failf("the file", "holds what nobody named: %s", text == NULL ? "(none)" : text);
    }
    free(text);
    expect_quietly_kept("a part", file, (reply){NOON + 5, {{USED, "0.5"}, {RESET, "77"}}, DOOR, 1, 0});
    expect_kept("each with its own time", file, USED "=0.5@5:0.5 " SHARES "={\"a\":{\"used\":1}}@0:json " RESET "=77@5:77");
    free(file);
}

static void check_forms(void) {
    static const char *const values[][2] = {{"-1.5e2", "-150"}, {"soon", "unreadable"}, {"", "unreadable"}, {"0.4, 0.5", "unreadable"},
                                            {"{\"a\":", "unreadable"}, {"NaN", "unreadable"}, {"1e999", "unreadable"}, {"0x10", "unreadable"},
                                            {"[1]", "json"}, {"\"soon\"", "json"}, {"null", "json"}, {" 7 ", "7"}};
    for (size_t index = 0; index < sizeof values / sizeof *values; index++) {
        char expected[200];
        char *file = fresh_file();
        expect_quietly_kept(values[index][0], file, (reply){NOON, {{USED, values[index][0]}}, DOOR, 1, 0});
        snprintf(expected, sizeof expected, USED "=%s@0:%s", values[index][0], values[index][1]);
        expect_kept(values[index][0], file, expected);
        free(file);
    }
}

static void check_order(void) {
    char *file = fresh_file();
    expect_quietly_kept("the newer", file, (reply){NOON, {{USED, "0.5"}}, DOOR, 1, 0});
    expect_quietly_kept("the older", file, (reply){NOON - 1, {{USED, "0.4"}, {RESET, "7"}}, DOOR, 1, 0});
    expect_kept("an older reply adds only what no newer one told", file, USED "=0.5@0:0.5 " RESET "=7@-1:7");
    expect_quietly_kept("the older of another door", file, (reply){NOON - 1, {{USED, "0.3"}}, OTHER_DOOR, 1, 0});
    expect_kept("an older reply of another door", file, USED "=0.5@0:0.5 " RESET "=7@-1:7");
    expect_quietly_kept("the clock set back", file, (reply){NOON - 11 * MINUTE, {{USED, "0.1"}}, DOOR, 1, 0});
    expect_kept("a clock set back stops no later value", file, USED "=0.1@-660000:0.1 " RESET "=7@-1:7");
    free(file);
}

static void check_logins(void) {
    char *file = fresh_file();
    expect_quietly_kept("the first login", file, (reply){NOON, {{USED, "0.5"}, {RESET, "7"}}, DOOR, 1, 0});
    expect_quietly_kept("the second", file, (reply){NOON + 1, {{USED, "0.1"}}, DOOR, 2, 0});
    expect_kept("nothing of the login before is left", file, USED "=0.1@1:0.1");
    expect_quietly_kept("a late reply on the first", file, (reply){NOON + 2, {{USED, "0.6"}}, DOOR, 1, 0});
    expect_kept("a late reply on the login before", file, USED "=0.1@1:0.1");
    expect_quietly_kept("a refused reply on a third", file, (reply){NOON + 3, {{"x-request", "r"}}, DOOR, 3, 401});
    expect_kept("a refused reply tells of no login", file, USED "=0.1@1:0.1");
    expect_quietly_kept("a reply of another door without figures", file, (reply){NOON + 3, {{"x-request", "r"}}, OTHER_DOOR, 9, 0});
    expect_kept("another door cannot know whether the login changed", file, USED "=0.1@1:0.1");
    expect_quietly_kept("a good reply on a third", file, (reply){NOON + 4, {{"x-request", "r"}}, DOOR, 3, 0});
    expect_kept("a login that has no figures", file, "nothing");
    expect_quietly_kept("a late reply on the second", file, (reply){NOON + 5, {{USED, "0.2"}}, DOOR, 2, 0});
    expect_kept("a late reply after the figures went", file, "nothing");
    expect_quietly_kept("another door", file, (reply){NOON + 6, {{RESET, "9"}}, OTHER_DOOR, 1, 0});
    expect_kept("another door's figures stand alone", file, RESET "=9@6:9");
    free(file);
}

/** Whether keeping the reply left the file's bytes as they were, which a note at its end tells. */
static int is_left_alone(const char *file, reply came) {
    char *text = support_read_text(file);
    char noted[4096];
    snprintf(noted, sizeof noted, "%s\n\n", text == NULL ? "" : text);
    support_write(file, noted);
    free(text);
    keep(file, came);
    text = support_read_text(file);
    int is_alone = text != NULL && strcmp(text, noted) == 0;
    free(text);
    return is_alone;
}

static void check_writes(void) {
    char *file = fresh_file();
    expect_quietly_kept("the first", file, (reply){NOON, {{USED, "0.5"}, {RESET, "7"}}, DOOR, 1, 0});
    if (!is_left_alone(file, (reply){NOON + MINUTE - 1, {{USED, "0.5"}, {RESET, "7"}}, DOOR, 1, 0})) {
        support_fail("the same values within a minute", "written again");
    }
    if (!is_left_alone(file, (reply){NOON + 1, {{USED, "0.5"}, {RESET, "7"}}, OTHER_DOOR, 1, 0})) {
        support_fail("the same values through another door", "written again");
    }
    if (!is_left_alone(file, (reply){NOON + 1, {{"x-request", "r"}}, DOOR, 1, 0})) {
        support_fail("a reply that carries none", "written");
    }
    if (is_left_alone(file, (reply){NOON + MINUTE, {{USED, "0.5"}, {RESET, "7"}}, DOOR, 1, 0})) {
        support_fail("the same values after a minute", "the time was not renewed");
    }
    expect_kept("the time renewed", file, USED "=0.5@60000:0.5 " RESET "=7@60000:7");
    if (is_left_alone(file, (reply){NOON + MINUTE + 1, {{USED, "0.6"}, {RESET, "7"}}, DOOR, 1, 0})) {
        support_fail("another value", "not written");
    }
    free(file);
}

static void check_files_that_cannot_be_used(void) {
    char *file = fresh_file();
    expect_quietly_kept("the first", file, (reply){NOON, {{USED, "0.5"}}, DOOR, 1, 0});
    support_write(file, "{\"format\":1,\"head");
    expect_kept("a file cut short", file, "damaged");
    expect_quietly_kept("a file cut short", file, (reply){NOON, {{USED, "0.6"}}, DOOR, 1, 0});
    expect_kept("a file cut short is begun anew", file, USED "=0.6@0:0.6");
    support_write(file, "{\"format\":1,\"door\":\"door-one\",\"login\":1,\"headers\":{\"a\":3,\"b\":{\"value\":\"1\"},\"c\":{\"value\":2,\"at\":1}}}");
    expect_kept("entries nobody wrote so", file, "nothing");
    support_write(file, "{\"format\":2,\"headers\":{}}");
    expect_kept("a newer version's file", file, "damaged");
    if (keep(file, (reply){NOON, {{USED, "0.6"}}, DOOR, 1, 0}) != SPISOR_OK || strstr(told, "cannot be used") == NULL) {
        support_failf("a newer version's file", "told \"%s\"", told);
    }
    char *text = support_read_text(file);
    expect_text("a newer version's file stays", "{\"format\":2,\"headers\":{}}", text == NULL ? "" : text);
    free(text);
    free(file);
}

static double seconds_now(void) {
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static void check_a_held_lock(void) {
    char *file = fresh_file();
    char lock_path[1200];
    spisor_lock *guard = NULL;
    expect_quietly_kept("the first", file, (reply){NOON, {{USED, "0.5"}}, DOOR, 1, 0});
    snprintf(lock_path, sizeof lock_path, "%s.lock", file);
    if (spisor_lock_file(lock_path, &guard) != SPISOR_OK) {
        support_fail("a held lock", "not taken");
    }
    double begun = seconds_now();
    if (keep(file, (reply){NOON + 1, {{USED, "0.6"}}, DOOR, 1, 0}) != SPISOR_OK || strstr(told, "is locked by another program") == NULL) {
        support_failf("a held lock", "told \"%s\"", told);
    }
    if (seconds_now() - begun > 2) {
        support_fail("a held lock", "waited for");
    }
    expect_quietly_kept("nothing to write needs no lock", file, (reply){NOON + 1, {{USED, "0.5"}}, DOOR, 1, 0});
    spisor_unlock(guard);
    expect_kept("a held lock", file, USED "=0.5@0:0.5");
    free(file);
}

/** One of several doors that write at once, each value telling its own time. */
typedef struct writer {
    const char *file;
    char door[16];
    int number;
    int failures;
} writer;

static void write_many(void *argument) {
    writer *own = argument;
    for (int turn = 0; turn < WRITES; turn++) {
        int time = turn * WRITERS + own->number;
        char value[16];
        snprintf(value, sizeof value, "%d", time);
        reply came = {NOON + time, {{USED, value}, {RESET, value}}, own->door, 1, 200};
        forebay_keep_headers_argument kept_now = argument_of(own->file, &came);
        forebay_keep_headers_answer answer = SPISOR_INIT(forebay_keep_headers_answer);
        own->failures += routing()->keep_headers(NULL, &kept_now, &answer, NULL) != SPISOR_OK;
        routing()->release_keep_headers_answer(NULL, &answer);
    }
}

/** The time both values tell, which is the one they were kept at, or -1 for a record no single reply left. */
static double time_told(const char *file) {
    forebay_kept_headers_argument argument = SPISOR_INIT(forebay_kept_headers_argument);
    forebay_kept_headers_answer answer = SPISOR_INIT(forebay_kept_headers_answer);
    argument.record_file = file;
    spisor_status status = routing()->kept_headers(NULL, &argument, &answer, NULL);
    double time = -1;
    if (status == SPISOR_OK && answer.state == FOREBAY_KEPT_NOTHING_KNOWN) {
        time = 0;
    } else if (status == SPISOR_OK && answer.header_count == 2 && answer.headers[0].number == answer.headers[1].number &&
               answer.headers[0].kept_at == NOON + answer.headers[0].number && answer.headers[1].kept_at == answer.headers[0].kept_at) {
        time = answer.headers[0].number;
    }
    routing()->release_kept_headers_answer(NULL, &answer);
    return time;
}

static void check_writers_at_once(void) {
    char *file = fresh_file();
    writer writers[WRITERS];
    test_thread threads[WRITERS];
    double latest = 0;
    int started = 0;
    for (; started < WRITERS; started++) {
        writers[started] = (writer){file, "", started, 0};
        snprintf(writers[started].door, sizeof writers[started].door, "door-%d", started);
        if (!start_test_thread(&threads[started], write_many, &writers[started])) {
            support_fail("writers at once", "a thread did not start");
            break;
        }
    }
    for (int look = 0; look < 200; look++) {
        double time = time_told(file);
        if (time < latest) {
            support_failf("writers at once", "read %g after %g", time, latest);
            break;
        }
        latest = time;
    }
    for (int index = 0; index < started; index++) {
        join_test_thread(&threads[index]);
        if (writers[index].failures != 0) {
            support_failf("writers at once", "writer %d failed %d times", index, writers[index].failures);
        }
    }
    expect_quietly_kept("the last of all", file, (reply){NOON + 9999, {{USED, "9999"}, {RESET, "9999"}}, DOOR, 1, 0});
    if (time_told(file) != 9999) {
        support_fail("writers at once", "the last reply is not what is kept");
    }
    free(file);
}

/** Expects the call refused, in a sentence that holds `named`. */
static void expect_answer(const char *label, spisor_status expected, const forebay_keep_headers_argument *argument, const char *named) {
    forebay_keep_headers_answer answer = SPISOR_INIT(forebay_keep_headers_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = routing()->keep_headers(NULL, argument, &answer, &refusal);
    if (status != expected || refusal.detail == NULL || strstr(refusal.detail, named) == NULL) {
        support_failf(label, "answered %d, %s", (int)status, refusal.detail == NULL ? "(nothing)" : refusal.detail);
    }
    routing()->release_keep_headers_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
}

static void check_refusals(void) {
    static const char *const credentials[] = {"Authorization", "proxy-authorization", "Cookie", "set-cookie", "X-Api-Key"};
    static const char *const holed[] = {USED, NULL};
    char *file = fresh_file();
    reply came = {NOON, {{USED, "1"}}, DOOR, 1, 0};
    forebay_keep_headers_argument argument = argument_of(file, &came);
    argument.name_count = 1;
    for (size_t index = 0; index < sizeof credentials / sizeof *credentials; index++) {
        argument.names = &credentials[index];
        expect_answer(credentials[index], SPISOR_REFUSED, &argument, credentials[index]);
    }
    argument.names = holed;
    argument.name_count = 2;
    expect_answer("a name that is missing", SPISOR_MALFORMED, &argument, "names");
    argument = argument_of(NULL, &came);
    expect_answer("no file", SPISOR_MALFORMED, &argument, "record_file");
    argument = argument_of(file, &came);
    argument.door = NULL;
    expect_answer("no door", SPISOR_MALFORMED, &argument, "door");
    argument = argument_of(file, &came);
    argument.now = strtod("inf", NULL);
    expect_answer("no time", SPISOR_MALFORMED, &argument, "now");
    expect_answer("no argument", SPISOR_MALFORMED, NULL, "keep_headers");
    expect_kept("a refused call", file, "nothing");
    expect_text("no file to read", "failed", kept(NULL));
    free(file);
}

/** One failing keep over a file that holds another value: 1 to go on, 0 once it ran whole or failed a check. */
static int fail_keep_once(const char *file, const reply *before, const reply *after, allocation_failure_mode mode, uint64_t attempt) {
    forebay_keep_headers_argument argument = argument_of(file, after);
    forebay_keep_headers_answer answer;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    remove(file);
    keep(file, *before);
    char *held = support_read_text(file);
    start_empty(&answer, sizeof answer);
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = empty_unless_answered(routing()->keep_headers(NULL, &argument, &answer, &refusal), &answer, sizeof answer);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    routing()->release_keep_headers_answer(NULL, &answer);
    routing()->release_refusal(NULL, &refusal);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    char *left = support_read_text(file);
    int is_whole = status == SPISOR_OUT_OF_MEMORY ? held != NULL && left != NULL && strcmp(held, left) == 0
                                                  : status == SPISOR_OK && strcmp(kept(file), USED "=0.6@1:0.6") == 0;
    free(held);
    free(left);
    if (leaked != 0 || !is_whole) {
        support_failf("keep_headers out of memory", "allocation %llu answered %d, leaking %lld", (unsigned long long)attempt, (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

static int fail_read_once(const char *file, allocation_failure_mode mode, uint64_t attempt) {
    forebay_kept_headers_argument argument = SPISOR_INIT(forebay_kept_headers_argument);
    forebay_kept_headers_answer answer;
    argument.record_file = file;
    start_empty(&answer, sizeof answer);
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = empty_unless_answered(routing()->kept_headers(NULL, &argument, &answer, NULL), &answer, sizeof answer);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    int is_whole = status == SPISOR_OUT_OF_MEMORY || (status == SPISOR_OK && answer.state == FOREBAY_KEPT_KNOWN && answer.header_count == 3);
    routing()->release_kept_headers_answer(NULL, &answer);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !is_whole) {
        support_failf("kept_headers out of memory", "allocation %llu answered %d, leaking %lld", (unsigned long long)attempt, (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

static void check_out_of_memory(allocation_failure_mode mode) {
    char *file = fresh_file();
    const reply before = {NOON, {{USED, "0.5"}, {RESET, "7"}}, OTHER_DOOR, 1, 0};
    const reply after = {NOON + 1, {{USED, "0.6"}}, DOOR, 1, 0};
    uint64_t attempt = 1;
    while (attempt < 5000 && fail_keep_once(file, &before, &after, mode, attempt)) {
        attempt++;
    }
    remove(file);
    const reply three = {NOON, {{USED, "0.5"}, {RESET, "soon"}, {SHARES, "{\"a\":[1]}"}}, DOOR, 1, 0};
    expect_quietly_kept("three", file, three);
    attempt = 1;
    while (attempt < 5000 && fail_read_once(file, mode, attempt)) {
        attempt++;
    }
    free(file);
}

int main(void) {
    naula_json_use_allocator();
    check_what_is_kept();
    check_forms();
    check_order();
    check_logins();
    check_writes();
    check_files_that_cannot_be_used();
    check_a_held_lock();
    check_writers_at_once();
    check_refusals();
    in_every_failure_mode(check_out_of_memory);
    if (support_failures == 0) {
        printf("routing_kept_headers_test: all checks passed\n");
    }
    return support_failures == 0 ? 0 : 1;
}

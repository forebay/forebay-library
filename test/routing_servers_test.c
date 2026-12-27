#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "support.h"

#include "allocation_failure.h"
#include "forebay/routing.h"
#include "kept_servers.h"
#include "naula/json.h"
#include "spisor/definition.h"
#include "spisor/lock.h"
#include "threads.h"

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

/**
 * @file
 * The record of who served each model last: what steps read and learn in memory, what keep_servers writes and takes in, and what each
 * of two hosts over one file knows of the other's.
 */

#define MODEL "my-large"
#define TURNS 200
#define NOON 1000000000.0
#define SAYS_AT(provider, at) \
    "{\"format\":1,\"served\":{\"my-large\":{\"provider\":\"" provider "\",\"at\":" at "},\"other\":{\"provider\":\"gamma\",\"at\":7}}}"
#define SAYS(provider) SAYS_AT(provider, "7")

#define CHECK(condition)                                                 \
    do {                                                                 \
        if (!(condition)) {                                              \
            support_failf("line", "%d: %s", __LINE__, #condition);       \
        }                                                                \
    } while (0)

static char told[1024];
static char unkept[1024];
/** When an answer comes. */
static double answered_at = NOON;
/** How many of alpha and beta offer the model. */
static size_t offering = 2;

static const forebay_routing_definition *routing(void) {
    return forebay_routing_definition_of();
}

/** A step over two providers that both offer the model, whose answer the caller releases. */
static forebay_step_answer step_with(forebay_servers *servers, const forebay_walk *walk, const forebay_report *report) {
    static const char *const providers[] = {"alpha", "beta"};
    static const forebay_catalog_model offered = {MODEL, "", 0, 0, 0, 0, 0, NULL, 0};
    static const forebay_catalog_provider catalog[] = {{"alpha", &offered, 1, 0, NULL, 0, NULL}, {"beta", &offered, 1, 0, NULL, 0, NULL}};
    static const forebay_session_plan plan = {sizeof(forebay_session_plan), NULL, 0, NULL, NULL};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    profile.native_model_pattern = "^acme-";
    argument.providers = providers;
    argument.provider_count = offering;
    argument.profile = &profile;
    argument.catalog = catalog;
    argument.catalog_count = offering;
    argument.model = MODEL;
    argument.interface_command = "host-cli ui";
    argument.session = &plan;
    argument.refreshed = report == NULL;
    argument.servers = servers;
    argument.walk = walk;
    argument.report = report;
    if (routing()->step(NULL, &argument, &answer, NULL) != SPISOR_OK) {
        support_fail("a step", "it was refused");
    }
    return answer;
}

static void release(forebay_step_answer *answer) {
    routing()->release_walk(NULL, answer->walk);
    routing()->release_step_answer(NULL, answer);
}

/** The provider the model goes to by what the record knows, `nobody` when that is refused. */
static const char *asked_of(forebay_servers *servers) {
    forebay_step_answer answer = step_with(servers, NULL, NULL);
    snprintf(told, sizeof told, "%s", answer.kind == FOREBAY_STEP_CALL_PROVIDER ? answer.provider : "nobody");
    release(&answer);
    return told;
}

static void expect_asked(forebay_servers *servers, const char *expected, const char *label) {
    if (strcmp(asked_of(servers), expected) != 0) {
        support_failf(label, "expected %s, asked %s", expected, told);
    }
}

/** Has the provider the record knows answer the model, which teaches the record so. */
static void answered_by_the_known(forebay_servers *servers, const char *expected, const char *label) {
    forebay_report report = SPISOR_INIT(forebay_report);
    forebay_step_answer first = step_with(servers, NULL, NULL);
    report.kind = FOREBAY_REPORT_RESPONSE;
    report.now = answered_at;
    if (first.walk == NULL) {
        support_fail(label, "nobody was asked");
        return;
    }
    forebay_step_answer done = step_with(servers, first.walk, &report);
    if (done.learned == NULL || strcmp(done.learned->provider, expected) != 0 || strcmp(done.learned->model, MODEL) != 0) {
        support_fail(label, done.learned == NULL ? "nothing was learned" : done.learned->provider);
    }
    release(&done);
    release(&first);
}

static char *file_saying(const char *text) {
    char *folder = support_scratch();
    char *file = support_join(folder, "served.json");
    if (text != NULL) {
        support_write(file, text);
    }
    free(folder);
    return file;
}

static void keep(forebay_servers *servers, const char *file) {
    keep_servers_in(servers, file, unkept, sizeof unkept);
}

static void expect_said(const char *file, const char *part, const char *label) {
    char *text = support_read_text(file);
    if (text == NULL || strstr(text, part) == NULL) {
        support_failf(label, "the file lacks %s: %s", part, text == NULL ? "" : text);
    }
    free(text);
}

static void expect_unkept(const char *file, const char *words, const char *label) {
    char expected[1024] = "";
    if (words != NULL) {
        snprintf(expected, sizeof expected, "the file %s %s", file, words);
    }
    if (strcmp(unkept, expected) != 0) {
        support_failf(label, "\n  expected %s\n  answer   %s", expected, unkept);
    }
}

static void a_step_neither_reads_nor_writes_the_file(void) {
    char *file = file_saying(SAYS("alpha"));
    forebay_servers *servers = servers_from(file);
    support_write(file, SAYS("beta"));
    expect_asked(servers, "alpha", "the file changed since it was read");
    answered_by_the_known(servers, "alpha", "an answer");
    expect_said(file, "\"beta\"", "an answer not kept yet");
    keep(servers, file);
    expect_unkept(file, NULL, "an answer kept");
    expect_said(file, "\"alpha\"", "an answer kept");
    expect_said(file, "\"gamma\"", "what the file says of another model");
    routing()->release_servers(NULL, servers);
    free(file);
}

static void a_host_learns_of_another_ones_with_its_next_keep_and_never_loses_its_own(void) {
    char *file = file_saying(SAYS("alpha"));
    forebay_servers *mine = servers_from(file);
    forebay_servers *others = servers_from(file);
    support_write(file, SAYS("beta"));
    keep(others, file);
    answered_by_the_known(others, "beta", "the other host");
    expect_asked(mine, "alpha", "before the next keep");
    keep(mine, file);
    expect_asked(mine, "beta", "after the next keep");
    support_write(file, SAYS("alpha"));
    answered_by_the_known(mine, "beta", "its own");
    keep(mine, file);
    expect_asked(mine, "beta", "its own, though another host wrote meanwhile");
    expect_said(file, "\"beta\"", "the last one that served");
    remove(file);
    keep(mine, file);
    expect_asked(mine, "nobody", "a file the user removed");
    routing()->release_servers(NULL, others);
    routing()->release_servers(NULL, mine);
    free(file);
}

static void what_cannot_be_written_stands_and_is_tried_again(void) {
    static const char NEWER[] = "{\"format\":2,\"served\":{\"my-large\":{\"provider\":\"beta\"}}}";
    char *file = file_saying(SAYS("alpha"));
    char lock_file[1024];
    spisor_lock *held = NULL;
    forebay_servers *servers = servers_from(file);
    support_write(file, NEWER);
    keep(servers, file);
    expect_unkept(file, "cannot be used, so it is not known which provider served a model before", "nothing to keep");
    expect_asked(servers, "alpha", "what the file said before");
    answered_by_the_known(servers, "alpha", "a file of a newer format");
    keep(servers, file);
    expect_unkept(file, "cannot be used, so which provider served a model is not kept", "a file of a newer format");
    support_write(file, SAYS("beta"));
    snprintf(lock_file, sizeof lock_file, "%s.lock", file);
    CHECK(spisor_lock_file(lock_file, &held) == SPISOR_OK);
    keep(servers, file);
    expect_unkept(file, "is locked by another program, so which provider served a model is not kept", "a held lock");
    expect_asked(servers, "alpha", "its own, though the file says another");
    spisor_unlock(held);
    keep(servers, file);
    expect_unkept(file, NULL, "a lock given back");
    expect_said(file, "\"alpha\"", "a lock given back");
    routing()->release_servers(NULL, servers);
    free(file);
}

static void a_file_that_cannot_be_read_at_the_start_is_an_empty_record(void) {
    char *file = file_saying("{\"format\":1,\"ser");
    forebay_servers *servers = NULL;
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    expect_asked(servers, "nobody", "a new record");
    keep(servers, file);
    expect_unkept(file, "cannot be used, so it is not known which provider served a model before", "a damaged file");
    expect_asked(servers, "nobody", "a damaged file");
    routing()->release_servers(NULL, servers);
    free(file);
}

static void expect_after_a_keep(const char *text, double at, const char *expected, const char *label) {
    char *file = file_saying(SAYS("alpha"));
    forebay_servers *servers = servers_from(file);
    answered_at = at;
    answered_by_the_known(servers, "alpha", label);
    support_write(file, text);
    keep(servers, file);
    expect_unkept(file, NULL, label);
    expect_said(file, expected, label);
    expect_asked(servers, strncmp(expected, "beta", 4) == 0 ? "beta" : "alpha", label);
    answered_at = NOON;
    routing()->release_servers(NULL, servers);
    free(file);
}

/** The record is kept at noon, which is 1000000000. */
static void the_newer_choice_stays_whichever_is_written_last(void) {
    expect_after_a_keep(SAYS_AT("beta", "999999001"), NOON - 1000, "beta\",", "another host's newer choice");
    expect_after_a_keep(SAYS_AT("beta", "999998999"), NOON - 1000, "alpha", "another host's older choice");
    expect_after_a_keep(SAYS_AT("beta", "1000600000"), NOON, "beta", "ten minutes ahead");
    expect_after_a_keep(SAYS_AT("beta", "1000600001"), NOON, "alpha", "ahead by a clock that was set back");
    expect_after_a_keep(SAYS_AT("alpha", "1000600001"), NOON, "1000000000", "its own provider at a time that is unknown");
    expect_after_a_keep(SAYS_AT("beta", "7"), NOON + 5000000, "1000000000", "learned before the clock was set back");
    expect_after_a_keep(SAYS_AT("alpha", "999940001"), NOON, "999940001", "less than a minute old");
    expect_after_a_keep(SAYS_AT("alpha", "999940000"), NOON, "1000000000", "a minute old");
    expect_after_a_keep("", NOON, "alpha", "an empty file");
    expect_after_a_keep("{\"format\":1,\"served\":{\"my-large\":{\"provider\":\"beta\"}}}", NOON, "alpha", "a choice without a time");
}

static uint32_t is_read_after_a_keep(forebay_servers *servers, const char *file) {
    forebay_keep_servers_argument argument = SPISOR_INIT(forebay_keep_servers_argument);
    forebay_keep_servers_answer answer = SPISOR_INIT(forebay_keep_servers_answer);
    argument.servers = servers;
    argument.record_file = file;
    argument.now = NOON;
    CHECK(routing()->keep_servers(NULL, &argument, &answer, NULL) == SPISOR_OK);
    uint32_t is_read = answer.is_read;
    routing()->release_keep_servers_answer(NULL, &answer);
    return is_read;
}

/** One provider alone offers the model, so it is chosen without a record too. */
static forebay_step_answer chosen_alone(forebay_servers *servers, const forebay_walk *walk) {
    forebay_report report = SPISOR_INIT(forebay_report);
    report.kind = FOREBAY_REPORT_RESPONSE;
    report.now = NOON;
    offering = 1;
    forebay_step_answer answer = step_with(servers, walk, walk == NULL ? NULL : &report);
    offering = 2;
    return answer;
}

/** A folder stands in the file's place, which cannot be read, until `is_before_the_answer` or after it. */
static void expect_a_choice_not_read_to_stay(const char *text, int is_before_the_answer, const char *expected, const char *label) {
    char *file = support_scratch();
    char *other = file_saying(text);
    forebay_servers *servers = NULL;
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    CHECK(is_read_after_a_keep(servers, file) == 0);
    forebay_step_answer first = chosen_alone(servers, NULL);
    if (is_before_the_answer) {
        CHECK(is_read_after_a_keep(servers, other) == 1);
    }
    forebay_step_answer done = chosen_alone(servers, first.walk);
    if (done.learned == NULL || !done.learned->is_unread || strcmp(done.learned->provider, "alpha") != 0) {
        support_fail(label, "it was not learned as chosen without the file");
    }
    if (is_before_the_answer) {
        expect_asked(servers, strstr(expected, "beta") != NULL ? "beta" : "alpha", label);
    }
    if (!is_before_the_answer) {
        CHECK(is_read_after_a_keep(servers, file) == 0);
        keep(servers, file);
        expect_unkept(file, "cannot be used, so which provider served a model is not kept", label);
    }
    CHECK(is_read_after_a_keep(servers, other) == 1);
    expect_said(other, expected, label);
    expect_asked(servers, strstr(expected, "beta") != NULL ? "beta" : "alpha", label);
    release(&done);
    release(&first);
    routing()->release_servers(NULL, servers);
    free(other);
    free(file);
}

static void what_was_chosen_without_the_file_replaces_nothing_learned_with_it(void) {
    static const char LABEL[] = "a choice without the file after one with it";
    char *file = support_scratch();
    char *other = file_saying(SAYS("beta"));
    forebay_servers *servers = NULL;
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    CHECK(is_read_after_a_keep(servers, file) == 0);
    forebay_step_answer first = chosen_alone(servers, NULL);
    CHECK(is_read_after_a_keep(servers, other) == 1);
    answered_by_the_known(servers, "beta", LABEL);
    forebay_step_answer done = chosen_alone(servers, first.walk);
    keep(servers, other);
    expect_said(other, "1000000000", LABEL);
    release(&done);
    release(&first);
    routing()->release_servers(NULL, servers);
    free(other);
    free(file);
}

static void what_was_chosen_without_the_file_replaces_no_choice_in_it(void) {
    static const char NOTHING[] = "{\"format\":1,\"served\":{}}";
    for (int is_before = 0; is_before < 2; is_before++) {
        expect_a_choice_not_read_to_stay(SAYS("beta"), is_before, "beta", "another choice in the file");
        expect_a_choice_not_read_to_stay(NOTHING, is_before, "\"alpha\"", "no choice in the file");
    }
    forebay_servers *servers = NULL;
    char *file = file_saying(NULL);
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    CHECK(is_read_after_a_keep(servers, file) == 1);
    routing()->release_servers(NULL, servers);
    free(file);
}

#if !defined(_WIN32)

/** `closed` is the file or its folder. */
static void expect_kept_out(const char *file, const char *closed, const char *label) {
    struct stat before;
    forebay_servers *servers = NULL;
    CHECK(stat(closed, &before) == 0 && chmod(closed, 0) == 0);
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    CHECK(is_read_after_a_keep(servers, file) == 0);
    forebay_step_answer first = chosen_alone(servers, NULL);
    forebay_step_answer done = chosen_alone(servers, first.walk);
    keep(servers, file);
    expect_unkept(file, "cannot be used, so which provider served a model is not kept", label);
    CHECK(is_read_after_a_keep(servers, file) == 0);
    CHECK(chmod(closed, before.st_mode & 0777) == 0);
    expect_said(file, "\"beta\"", label);
    CHECK(is_read_after_a_keep(servers, file) == 1);
    expect_said(file, "\"beta\"", label);
    expect_asked(servers, "beta", label);
    release(&done);
    release(&first);
    routing()->release_servers(NULL, servers);
}

/** Root opens every file, so it shows nothing here. */
static void a_file_nobody_gave_the_rights_to_is_not_written_over(void) {
    if (geteuid() == 0) {
        return;
    }
    char *file = file_saying(SAYS("beta"));
    char folder[1024];
    snprintf(folder, sizeof folder, "%.*s", (int)(strrchr(file, '/') - file), file);
    expect_kept_out(file, file, "a file without rights");
    expect_kept_out(file, folder, "a folder without rights");
    free(file);
}

#endif

typedef struct keeper {
    forebay_servers *servers;
    const char *file;
} keeper;

static void keep_many(void *argument) {
    keeper *own = argument;
    char ignored[1024];
    for (int turn = 0; turn < TURNS; turn++) {
        keep_servers_in(own->servers, own->file, ignored, sizeof ignored);
    }
}

static void steps_run_while_the_record_is_kept(void) {
    char *file = file_saying(SAYS("alpha"));
    keeper own = {servers_from(file), file};
    test_thread thread;
    if (!start_test_thread(&thread, keep_many, &own)) {
        support_fail("steps beside a keep", "the thread did not start");
        return;
    }
    for (int turn = 0; turn < TURNS * 5; turn++) {
        answered_by_the_known(own.servers, "alpha", "steps beside a keep");
    }
    join_test_thread(&thread);
    keep(own.servers, file);
    expect_said(file, "\"alpha\"", "steps beside a keep");
    routing()->release_servers(NULL, own.servers);
    free(file);
}

static void what_is_missing_is_refused(void) {
    forebay_keep_servers_argument argument = SPISOR_INIT(forebay_keep_servers_argument);
    forebay_keep_servers_answer answer = SPISOR_INIT(forebay_keep_servers_answer);
    forebay_servers *servers = NULL;
    CHECK(routing()->servers_open(NULL, NULL, NULL) == SPISOR_MALFORMED);
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_OK);
    CHECK(routing()->servers_open(NULL, &servers, NULL) == SPISOR_MALFORMED);
    CHECK(routing()->keep_servers(NULL, NULL, &answer, NULL) == SPISOR_MALFORMED);
    argument.servers = servers;
    CHECK(routing()->keep_servers(NULL, &argument, &answer, NULL) == SPISOR_MALFORMED);
    argument.servers = NULL;
    argument.record_file = "served.json";
    argument.now = NOON;
    CHECK(routing()->keep_servers(NULL, &argument, &answer, NULL) == SPISOR_MALFORMED);
    routing()->release_servers(NULL, servers);
    routing()->release_servers(NULL, NULL);
}

/** One failing keep of a changed server: 1 to go on, 0 once it ran whole or failed a check. */
static int fail_keep_once(const char *file, allocation_failure_mode mode, uint64_t attempt) {
    forebay_keep_servers_argument argument = SPISOR_INIT(forebay_keep_servers_argument);
    forebay_keep_servers_answer answer;
    support_write(file, SAYS("alpha"));
    int64_t baseline = spisor_memory_live_blocks();
    forebay_servers *servers = servers_from(file);
    answered_by_the_known(servers, "alpha", "out of memory");
    support_write(file, SAYS("beta"));
    argument.servers = servers;
    argument.record_file = file;
    argument.now = NOON;
    start_empty(&answer, sizeof answer);
    fail_allocation(mode, attempt);
    spisor_status status = empty_unless_answered(routing()->keep_servers(NULL, &argument, &answer, NULL), &answer, sizeof answer);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    routing()->release_keep_servers_answer(NULL, &answer);
    int is_answered = status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY;
    expect_asked(servers, "alpha", "what was learned, out of memory");
    keep(servers, file);
    expect_said(file, "\"alpha\"", "kept once memory is there");
    routing()->release_servers(NULL, servers);
    int64_t leaked = spisor_memory_live_blocks() - baseline;
    if (leaked != 0 || !is_answered) {
        support_failf("keep_servers out of memory", "allocation %llu answered %d, leaking %lld", (unsigned long long)attempt, (int)status, (long long)leaked);
        return 0;
    }
    return failed;
}

static int fail_open_once(allocation_failure_mode mode, uint64_t attempt) {
    forebay_servers *servers = NULL;
    int64_t baseline = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = routing()->servers_open(NULL, &servers, NULL);
    int failed = spisor_memory_failed();
    spisor_memory_fail_at(0);
    CHECK(status == SPISOR_OK || (status == SPISOR_OUT_OF_MEMORY && servers == NULL));
    routing()->release_servers(NULL, servers);
    CHECK(spisor_memory_live_blocks() == baseline);
    return failed;
}

static void nothing_is_lost_out_of_memory(allocation_failure_mode mode) {
    char *file = file_saying(NULL);
    uint64_t attempt = 1;
    while (attempt < 5000 && fail_keep_once(file, mode, attempt)) {
        attempt++;
    }
    CHECK(attempt > 1);
    attempt = 1;
    while (attempt < 100 && fail_open_once(mode, attempt)) {
        attempt++;
    }
    CHECK(attempt > 1);
    free(file);
}

int main(void) {
    naula_json_use_allocator();
    a_step_neither_reads_nor_writes_the_file();
    a_host_learns_of_another_ones_with_its_next_keep_and_never_loses_its_own();
    what_cannot_be_written_stands_and_is_tried_again();
    a_file_that_cannot_be_read_at_the_start_is_an_empty_record();
    the_newer_choice_stays_whichever_is_written_last();
    what_was_chosen_without_the_file_replaces_no_choice_in_it();
    what_was_chosen_without_the_file_replaces_nothing_learned_with_it();
#if !defined(_WIN32)
    a_file_nobody_gave_the_rights_to_is_not_written_over();
#endif
    steps_run_while_the_record_is_kept();
    what_is_missing_is_refused();
    in_every_failure_mode(nothing_is_lost_out_of_memory);
    return support_summary("routing_servers_test");
}

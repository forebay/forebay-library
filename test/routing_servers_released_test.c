#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "forebay/routing.h"
#include "kept_servers.h"
#include "spisor/lock.h"
#include "support.h"
#include "threads.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/**
 * @file
 * A host whose stop does not wait for a slow disk releases the record while a call still keeps it.
 */

/** Below the tenth of a second a call waits for the lock this test holds. */
#define UNTIL_THE_CALL_WAITS_MILLISECONDS 40

#define CHECK(condition)                            \
    do {                                            \
        if (!(condition)) {                         \
            support_fail("line", #condition);       \
        }                                           \
    } while (0)

typedef struct keeper {
    forebay_servers *servers;
    const char *file;
    char unkept[1024];
} keeper;

static void keep_once(void *argument) {
    keeper *own = argument;
    keep_servers_in(own->servers, own->file, own->unkept, sizeof own->unkept);
}

static void rest(void) {
#if defined(_WIN32)
    Sleep(UNTIL_THE_CALL_WAITS_MILLISECONDS);
#else
    const struct timespec moment = {0, UNTIL_THE_CALL_WAITS_MILLISECONDS * 1000000};
    nanosleep(&moment, NULL);
#endif
}

/** Has the one provider there is answer the model, so that the record has something to write. */
static void learn(forebay_servers *servers) {
    const forebay_routing_definition *routing = kept_servers_routing();
    static const char *const alpha[] = {"alpha"};
    static const forebay_catalog_model model = {"my-large", "My Large", 0, 0, 0, 0, 0, NULL, 0};
    static const forebay_catalog_provider catalog[] = {{"alpha", &model, 1, 0, NULL, 0, NULL}};
    static const forebay_session_plan plan = {sizeof(forebay_session_plan), NULL, 0, NULL, NULL};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument asked = SPISOR_INIT(forebay_step_argument);
    forebay_step_argument answered = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer first = SPISOR_INIT(forebay_step_answer);
    forebay_step_answer done = SPISOR_INIT(forebay_step_answer);
    forebay_report report = SPISOR_INIT(forebay_report);
    asked.model = "my-large";
    asked.providers = alpha;
    asked.provider_count = 1;
    asked.catalog = catalog;
    asked.catalog_count = 1;
    asked.servers = servers;
    asked.session = &plan;
    asked.interface_command = "host-cli ui";
    asked.profile = &profile;
    profile.native_model_pattern = "^acme-";
    CHECK(routing->step(NULL, &asked, &first, NULL) == SPISOR_OK && first.walk != NULL);
    answered = asked;
    answered.walk = first.walk;
    report.kind = FOREBAY_REPORT_RESPONSE;
    answered.report = &report;
    CHECK(routing->step(NULL, &answered, &done, NULL) == SPISOR_OK && done.learned != NULL);
    routing->release_walk(NULL, done.walk);
    routing->release_step_answer(NULL, &done);
    routing->release_walk(NULL, first.walk);
    routing->release_step_answer(NULL, &first);
}

int main(void) {
    char *folder = support_scratch();
    char *file = support_join(folder, "served.json");
    char lock_file[1024];
    spisor_lock *held = NULL;
    test_thread thread;
    keeper own = {servers_from(file), file, ""};
    learn(own.servers);
    snprintf(lock_file, sizeof lock_file, "%s.lock", file);
    CHECK(spisor_lock_file(lock_file, &held) == SPISOR_OK);
    if (start_test_thread(&thread, keep_once, &own)) {
        rest();
        kept_servers_routing()->release_servers(NULL, own.servers);
        join_test_thread(&thread);
        CHECK(strstr(own.unkept, "is locked by another program") != NULL);
    } else {
        support_fail("a release beside a keep", "the thread did not start");
    }
    spisor_unlock(held);
    free(file);
    free(folder);
    return support_summary("routing_servers_released_test");
}

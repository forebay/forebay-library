#include "forebay/routing.h"
#include "kept_servers.h"
#include "support.h"

#include <stdlib.h>
#include <string.h>

/**
 * @file
 * A step asks its host to read the record of who served a model only where the record could change to whom the model goes.
 */

#define MODEL "my-large"

typedef struct question {
    const char *label;
    size_t offering;
    const char *model;
    uint32_t operation;
    const forebay_session_plan *plan;
    size_t slot_count;
    uint32_t is_awaited;
    uint32_t expected;
    /** Whether Gamma, of which the plan does not tell, runs too without offering the model. */
    int is_gamma_running;
} question;

static const forebay_planned_provider alone[] = {{"alpha-login", 1, 0, 0, 0, 0, "it runs"}};
static const forebay_planned_provider beside_a_stopped[] = {{"alpha", 1, 0, 0, 0, 0, "it runs"}, {"beta", 0, 0, 0, 0, 0, "it stopped"}};
static const forebay_planned_provider beside_a_silent[] = {{"alpha", 1, 0, 0, 0, 0, "it runs"}, {"beta-login", 1, 0, 0, 0, 0, "it runs"}};
static const forebay_planned_provider beside_one_off[] = {{"alpha", 1, 0, 0, 0, 0, "it runs"}, {"beta", 1, 0, 0, 1, 0, "it is off"}};
static const forebay_planned_provider beside_one_removed[] = {{"alpha", 1, 0, 0, 0, 0, "it runs"}, {"beta", 0, 0, 0, 0, 1, "it is gone"}};

#define PLAN(providers) {sizeof(forebay_session_plan), providers, sizeof(providers) / sizeof(providers)[0], NULL, NULL}
static const forebay_session_plan only_alpha = PLAN(alone);
static const forebay_session_plan with_a_stopped = PLAN(beside_a_stopped);
static const forebay_session_plan with_a_silent = PLAN(beside_a_silent);
static const forebay_session_plan with_one_off = PLAN(beside_one_off);
static const forebay_session_plan with_one_removed = PLAN(beside_one_removed);
static const forebay_session_plan untold = {sizeof(forebay_session_plan), NULL, 0, "its file is cut short", NULL};

static const question questions[] = {
    {"two offer it", 2, MODEL, 0, &only_alpha, 0, 0, FOREBAY_STEP_READ_SERVERS, 0},
    {"two offer it, which was waited for", 2, MODEL, 0, &only_alpha, 0, 1, FOREBAY_STEP_REPLY, 0},
    {"one offers it and is alone", 1, MODEL, 0, &only_alpha, 0, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"one offers it, nobody asked who else there is", 1, MODEL, 0, NULL, 0, 0, FOREBAY_STEP_ASK_SESSION, 0},
    {"one offers it, another stopped", 1, MODEL, 0, &with_a_stopped, 0, 0, FOREBAY_STEP_READ_SERVERS, 0},
    {"one offers it, another stopped, which was waited for", 1, MODEL, 0, &with_a_stopped, 0, 1, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"one offers it, another runs and is not there yet", 1, MODEL, 0, &with_a_silent, 0, 0, FOREBAY_STEP_READ_SERVERS, 0},
    {"one offers it, another is not there yet and a third runs", 1, MODEL, 0, &with_a_silent, 0, 0, FOREBAY_STEP_READ_SERVERS, 1},
    {"one offers it, another is switched off", 1, MODEL, 0, &with_one_off, 0, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"one offers it, another was removed", 1, MODEL, 0, &with_one_removed, 0, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"one offers it, who else there is cannot be told", 1, MODEL, 0, &untold, 0, 0, FOREBAY_STEP_READ_SERVERS, 0},
    {"a slot names the provider", 2, "large", 0, &with_a_stopped, 1, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"a slot holds the model", 2, MODEL, 0, &with_a_stopped, 1, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"a full id names the provider", 2, "alpha:" MODEL, 0, &with_a_stopped, 0, 0, FOREBAY_STEP_CALL_PROVIDER, 0},
    {"a count of tokens", 1, MODEL, FOREBAY_OPERATION_COUNT_TOKENS, &with_a_stopped, 0, 0, FOREBAY_STEP_ESTIMATE_TOKENS, 0},
};

static uint32_t kind_of(const question *asked, forebay_servers *servers) {
    static const char *const both[] = {"alpha", "beta"};
    static const char *const with_gamma[] = {"alpha", "gamma"};
    static const forebay_catalog_model offered = {MODEL, "", 0, 0, 0, 0, 0, NULL, 0};
    static const forebay_catalog_provider catalog[] = {{"alpha", &offered, 1, 0, NULL, 0, NULL}, {"beta", &offered, 1, 0, NULL, 0, NULL}};
    static const forebay_assignment target = {"alpha", MODEL, NULL, 0};
    static const forebay_slot slot = {"large", &target, 1};
    forebay_routing_profile profile = SPISOR_INIT(forebay_routing_profile);
    forebay_step_argument argument = SPISOR_INIT(forebay_step_argument);
    forebay_step_answer answer = SPISOR_INIT(forebay_step_answer);
    profile.native_model_pattern = "^acme-";
    argument.providers = asked->is_gamma_running ? with_gamma : both;
    argument.provider_count = asked->is_gamma_running ? 2 : asked->offering;
    argument.profile = &profile;
    argument.slots = &slot;
    argument.slot_count = asked->slot_count;
    argument.catalog = catalog;
    argument.catalog_count = asked->offering;
    argument.model = asked->model;
    argument.operation = asked->operation;
    argument.interface_command = "host-cli ui";
    argument.session = asked->plan;
    argument.refreshed = 1;
    argument.servers = servers;
    argument.servers_awaited = asked->is_awaited;
    if (kept_servers_routing()->step(NULL, &argument, &answer, NULL) != SPISOR_OK) {
        support_fail(asked->label, "the step was refused");
    }
    uint32_t kind = answer.kind;
    kept_servers_routing()->release_walk(NULL, answer.walk);
    kept_servers_routing()->release_step_answer(NULL, &answer);
    return kind;
}

int main(void) {
    forebay_servers *unread = NULL;
    char *folder = support_scratch();
    char *missing = support_join(folder, "served.json");
    if (kept_servers_routing()->servers_open(NULL, &unread, NULL) != SPISOR_OK) {
        support_fail("servers_open", "it was refused");
    }
    forebay_servers *read = servers_from(missing);
    for (size_t index = 0; index < sizeof questions / sizeof questions[0]; index++) {
        const question *asked = &questions[index];
        uint32_t kind = kind_of(asked, unread);
        if (kind != asked->expected) {
            support_failf(asked->label, "expected step %u, answered %u", asked->expected, kind);
        }
        if (kind_of(asked, read) == FOREBAY_STEP_READ_SERVERS) {
            support_fail(asked->label, "a record that was read is to be read");
        }
    }
    kept_servers_routing()->release_servers(NULL, read);
    kept_servers_routing()->release_servers(NULL, unread);
    free(missing);
    free(folder);
    return support_summary("routing_servers_unread_test");
}

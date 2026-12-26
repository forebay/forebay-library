#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/** Memory running out at each allocation in turn, on the pages' thread and in their slow work: said, never leaked. */

#include "pages_orchard.h"
#include "allocation.h"
#include "spisor/json_allocation.h"
#include "support.h"

typedef void (*walk)(void);

static void step(void) {
    run_all_work();
    terminal_tell(&terminal);
}

static void look_at_every_page(void) {
    terminal_open(&terminal, "reach/providers");
    step();
    terminal_enter(&terminal, "accounts");
    terminal_open(&terminal, "reach/pick/main");
    step();
    terminal_enter(&terminal, "model/plum/stone-1");
}

/** An answer that could not be made is empty, and the same question is answered once there is memory. */
static void ask_for_the_offers(void) {
    forebay_pages_offers_answer answer = SPISOR_INIT(forebay_pages_offers_answer);
    spisor_status status = pages_definition()->offers(NULL, pages, &answer, NULL);
    if (status != SPISOR_OK && (status != SPISOR_OUT_OF_MEMORY || answer.providers != NULL || answer.storage != NULL)) {
        support_failf("offers", "answered %d and left something", (int)status);
    }
    pages_definition()->release_offers_answer(NULL, &answer);
}

static void look_at_the_offers(void) {
    ask_for_the_offers();
    run_all_work();
    ask_for_the_offers();
}

static void look_at_accounts_and_keys(void) {
    services.answers[1].result = KEYED_LISTING;
    terminal_open(&terminal, "reach/pick/main");
    step();
    terminal_open(&terminal, "reach/accounts");
    terminal_enter(&terminal, "account/quince/mill/2");
    terminal_open(&terminal, "reach/accounts/quince/mill");
    terminal_open(&terminal, "reach/provider/quince/eve");
    terminal_open(&terminal, "reach/providers");
}

static void add_with_a_key(void) {
    services.reach = "https://kiln.example";
    services.answers[2] = (stand_in_answer){"quince", "add",
                                            "{\"ask\":{\"input\":\"models\",\"say\":\"Which\",\"choices\":["
                                            "{\"value\":\"clay\",\"label\":\"Clay " TYPED_KEY "\",\"marked\":true}]}}",
                                            NULL};
    terminal_open(&terminal, "reach/add");
    step();
    terminal_enter(&terminal, "ready/quince/add/kiln");
    terminal_fill(&terminal, "key", TYPED_KEY);
    terminal_enter(&terminal, "send");
    step();
    terminal_enter(&terminal, "yes");
    step();
    services.answers[2].result = "{\"said\":\"Saved " TYPED_KEY "\"}";
    terminal_enter(&terminal, "send");
    step();
}

static void fail_over_it(void) {
    services.answers[2] = (stand_in_answer){"quince", "set-key", NULL, "refused " TYPED_KEY};
    terminal_open(&terminal, "reach/provider/quince/mill");
    step();
    terminal_enter(&terminal, "action/set-key");
    terminal_fill(&terminal, "key", TYPED_KEY);
    terminal_enter(&terminal, "send");
    step();
}

static void leave_the_page(void) {
    terminal_escape(&terminal);
}

/** What a left action came to is said by this page, by the next one, or by the pages opened next. */
static void leave_an_action(void) {
    services.answers[2] = (stand_in_answer){"quince", "set-key", NULL, "refused " TYPED_KEY};
    terminal_open(&terminal, "reach/provider/quince/mill");
    step();
    services.meanwhile = leave_the_page;
    terminal_enter(&terminal, "action/set-key");
    terminal_fill(&terminal, "key", TYPED_KEY);
    terminal_enter(&terminal, "send");
    run_all_work();
    terminal_press(&terminal, "", "x");
    terminal_press(&terminal, "", "x");
    step();
    if (services.last_action[0] != '\0' && strstr(terminal.everything, "status Set a new key: ") == NULL &&
        strstr(terminal.everything, "status Memory ran out") == NULL) {
        support_fail("a left action", "nothing is said of it");
    }
}

/** How many openings told of a run that memory did not reach to name. */
static int unnamed_count;

static void close_over_an_action(void) {
    services.stopped_as = "stopped with " TYPED_KEY;
    leave_an_action();
    terminal_enter(&terminal, "action/set-key");
    terminal_fill(&terminal, "key", TYPED_KEY);
    services.meanwhile = leave_the_page;
    terminal_enter(&terminal, "send");
    run_all_work();
    pages_definition()->close(NULL, pages);
    pages = NULL;
    terminal.depth = 0;
    if (open_pages_here() == SPISOR_OK) {
        terminal_open(&terminal, "reach/providers");
        step();
        unnamed_count += terminal_shows(&terminal, "status Memory ran out over what an action came to.");
    }
}

/** One walk with the `point`th allocation failing, 0 for none; whether that many were made. */
static int walk_failing_at(walk walked, uint64_t point, const char *label) {
    two_connectors();
    int64_t blocks_before = spisor_memory_live_blocks();
    spisor_memory_fail_at(point);
    spisor_status status = open_pages_here();
    if (status == SPISOR_OK) {
        walked();
        close_pages_here();
    }
    int is_reached = spisor_memory_failed();
    spisor_memory_fail_at(0);
    support_case_count++;
    if (spisor_memory_live_blocks() != blocks_before) {
        support_failf(label, "blocks are left after failure %llu", (unsigned long long)point);
    }
    if (strstr(terminal.everything, TYPED_KEY) != NULL) {
        support_failf(label, "the key is shown after failure %llu", (unsigned long long)point);
    }
    if (strcmp(services.last_action, "quince/add") == 0 && strstr(services.last_input, TYPED_KEY) == NULL) {
        support_failf(label, "it ran without the key after failure %llu", (unsigned long long)point);
    }
    if (services.open_cancels != 0) {
        support_failf(label, "a cancel is left after failure %llu", (unsigned long long)point);
    }
    return is_reached;
}

static void walk_through(walk walked, const char *label) {
    uint64_t point = 1;
    walk_failing_at(walked, 0, label);
    while (support_failures == 0 && walk_failing_at(walked, point, label)) {
        point++;
    }
    printf("%s: %llu allocations\n", label, (unsigned long long)point - 1);
}

static int is_in_the_action(void) {
    return strcmp(terminal_top(&terminal), "reach/action") == 0;
}

/** One press of an action with the `point`th allocation of it failing; whether that many were made. */
static int press_failing_at(uint64_t point) {
    two_connectors();
    services.answers[2] = (stand_in_answer){"plum", "pause", "{}", NULL};
    open_pages_here();
    terminal_open(&terminal, "reach/provider/plum/ben");
    step();
    spisor_memory_fail_at(point);
    terminal.program->chosen(terminal.program->context, "reach/provider/plum/ben", "action/pause", "enter");
    int is_reached = spisor_memory_failed();
    spisor_memory_fail_at(0);
    terminal_follow(&terminal);
    support_case_count++;
    if (!is_in_the_action()) {
        if (!terminal_shows(&terminal, "status Memory ran out")) {
            support_failf("pressing", "nothing is said after failure %llu", (unsigned long long)point);
        }
        step();
        if (services.last_action[0] != '\0') {
            support_failf("pressing", "it ran without its page after failure %llu", (unsigned long long)point);
        }
        terminal_enter(&terminal, "action/pause");
    }
    if (!is_in_the_action()) {
        support_failf("pressing", "no action works after failure %llu", (unsigned long long)point);
    }
    step();
    if (strcmp(services.last_action, "plum/pause") != 0) {
        support_failf("pressing", "it did not run after failure %llu", (unsigned long long)point);
    }
    close_pages_here();
    return is_reached;
}

static void press_an_action(void) {
    uint64_t point = 1;
    while (press_failing_at(point)) {
        point++;
    }
    printf("pressing an action: %llu allocations\n", (unsigned long long)point - 1);
}

int main(void) {
    spisor_json_use_library_allocator();
    walk_through(look_at_every_page, "every page");
    walk_through(look_at_the_offers, "the offers");
    walk_through(look_at_accounts_and_keys, "accounts and keys");
    walk_through(add_with_a_key, "adding with a key");
    walk_through(fail_over_it, "a run that fails");
    walk_through(leave_an_action, "an action that was left");
    walk_through(close_over_an_action, "closing before it was said");
    if (unnamed_count == 0) {
        support_fail("closing before it was said", "no run without a name is told of");
    }
    press_an_action();
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

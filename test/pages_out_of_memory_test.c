#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/** Memory running out at each allocation in turn, on the pages' thread and in their slow work: said, never leaked. */

#include "pages_orchard.h"
#include "allocation.h"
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

int main(void) {
    walk_through(look_at_every_page, "every page");
    walk_through(add_with_a_key, "adding with a key");
    walk_through(fail_over_it, "a run that fails");
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

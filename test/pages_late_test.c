#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/** A connector that does not answer: what its row says, and that asking again never runs it twice at once. */

#include "pages/job.h"
#include "pages_orchard.h"
#include "support.h"

#define LATE "> Plum : no answer, r asks again"

static void expect(const char *label, int holds) {
    support_case_count++;
    if (!holds) {
        support_failf(label, "the page is\n%s", terminal.page);
    }
}

static void begin(void) {
    two_connectors();
    if (open_pages_here() != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
    terminal_open(&terminal, "reach/providers");
    run_next_work();
    terminal_tell(&terminal);
}

static void settle(void) {
    run_all_work();
    terminal_tell(&terminal);
}

/** Asks again, and lets the plugins be read, but none of the connectors answer. */
static void press_again(void) {
    terminal_press(&terminal, "", "r");
    for (int index = STAND_IN_WORK - 1; index >= 0; index--) {
        const pages_job *job = work[index].argument;
        if (work[index].run != NULL && !work[index].is_run && job->plugin == NULL) {
            run_work(&work[index]);
        }
    }
    terminal_tell(&terminal);
}

static void one_that_hangs_is_said_to(void) {
    begin();
    expect("at first it is asked", terminal_shows(&terminal, "> Plum : asking"));
    long before = terminal.changes;
    let_time_pass();
    expect("the page is told anew by itself", terminal.changes > before);
    terminal_tell(&terminal);
    expect("then it does not answer", terminal_shows(&terminal, LATE));
    close_pages_here();
}

static void asking_again_stops_the_old_run_first(void) {
    begin();
    let_time_pass();
    for (int pressed = 0; pressed < 5; pressed++) {
        press_again();
        expect("one run of each", waiting_work() == 2);
    }
    expect("what is waited for", terminal_shows(&terminal, "> Plum : stopping to ask again"));
    settle();
    expect("asked once more", services.run_count == 2 && terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
    expect("every cancel is given back", services.open_cancels == 0);
}

static void one_that_was_stopped_is_asked_though_the_plugins_cannot_be_read(void) {
    begin();
    let_time_pass();
    services.session_refusal = "the settings are damaged";
    press_again();
    settle();
    expect("it is asked as it was promised", services.run_count == 2 && terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
}

static void one_without_an_alarm_can_be_stopped_too(void) {
    alarms_are_out = 1;
    begin();
    expect("it is late at once", terminal_shows(&terminal, LATE));
    press_again();
    expect("and can be asked again", terminal_shows(&terminal, "> Plum : stopping to ask again"));
    alarms_are_out = 0;
    settle();
    expect("with an answer then", terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
}

static void one_that_is_not_late_is_not_stopped(void) {
    begin();
    press_again();
    expect("it is asked still", terminal_shows(&terminal, "> Plum : asking"));
    run_next_work();
    terminal_tell(&terminal);
    expect("and its answer counts", services.run_count == 1 && services.cancel_count == 0);
    close_pages_here();
}

static void one_that_answers_after_all_is_shown(void) {
    begin();
    let_time_pass();
    terminal_tell(&terminal);
    settle();
    expect("its answer", terminal_shows(&terminal, "> Plum : 1 of 2 limited") && services.run_count == 2);
    let_time_pass();
    terminal_tell(&terminal);
    expect("which stays", terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
}

static void one_switched_off_and_on_runs_once(void) {
    begin();
    const char *plum = services.manifests[1];
    const char *quince = services.manifests[2];
    services.manifests[1] = quince;
    services.manifests[2] = NULL;
    press_again();
    expect("it is off", !terminal_shows(&terminal, "> Plum"));
    services.manifests[1] = plum;
    services.manifests[2] = quince;
    press_again();
    expect("its old run is the one it has", waiting_work() == 2 && terminal_shows(&terminal, "> Plum : asking"));
    settle();
    expect("and it is asked anew after it", services.run_count == 4 && terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
}

int main(void) {
    one_that_hangs_is_said_to();
    asking_again_stops_the_old_run_first();
    one_that_was_stopped_is_asked_though_the_plugins_cannot_be_read();
    one_without_an_alarm_can_be_stopped_too();
    one_that_is_not_late_is_not_stopped();
    one_that_answers_after_all_is_shown();
    one_switched_off_and_on_runs_once();
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

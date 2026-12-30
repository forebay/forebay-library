#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/** The pages with the threads they really run on: what is slow holds up neither a page nor its end. */

#include "pages_orchard.h"
#include "spisor/mutex.h"
#include "support.h"

#if defined(_WIN32)
#include <windows.h>
#endif

/** How often a test looks for what has to come, resting in between. */
#define PATIENCE 1000

static spisor_mutex gate = SPISOR_MUTEX_INIT;
static int is_plum_held;
static int is_plum_running;
/** Whether Plum's runs go on although they are stopped. */
static int is_plum_deaf;
static int plum_runs;
static int most_plum_runs;
static int stopped_count;

static void rest(void) {
#if defined(_WIN32)
    Sleep(2);
#else
    const struct timespec moment = {0, 2000000};
    nanosleep(&moment, NULL);
#endif
}

static int read_flag(const int *flag) {
    spisor_mutex_lock(&gate);
    int value = *flag;
    spisor_mutex_unlock(&gate);
    return value;
}

static void set_flag(int *flag, int value) {
    spisor_mutex_lock(&gate);
    *flag = value;
    spisor_mutex_unlock(&gate);
}

static spisor_status open_cancel_here(void *context, runtime_processes_cancel **cancel, spisor_refusal *refusal) {
    spisor_mutex_lock(&gate);
    spisor_status status = stand_in_open_cancel(context, cancel, refusal);
    spisor_mutex_unlock(&gate);
    return status;
}

static spisor_status request_cancel_here(void *context, runtime_processes_cancel *cancel, spisor_refusal *refusal) {
    spisor_mutex_lock(&gate);
    spisor_status status = stand_in_request_cancel(context, cancel, refusal);
    spisor_mutex_unlock(&gate);
    return status;
}

static void release_cancel_here(void *context, runtime_processes_cancel *cancel) {
    spisor_mutex_lock(&gate);
    stand_in_release_cancel(context, cancel);
    spisor_mutex_unlock(&gate);
}

/** Plum's runs wait until the test lets them go on or they are stopped. */
static void wait_as_plum(const runtime_processes_run_action_argument *argument) {
    spisor_mutex_lock(&gate);
    is_plum_running = 1;
    plum_runs++;
    most_plum_runs = plum_runs > most_plum_runs ? plum_runs : most_plum_runs;
    spisor_mutex_unlock(&gate);
    while (read_flag(&is_plum_held) && (read_flag(&is_plum_deaf) || !read_flag(&argument->cancel->is_requested))) {
        rest();
    }
    if (read_flag(&argument->cancel->is_requested)) {
        spisor_mutex_lock(&gate);
        stopped_count++;
        spisor_mutex_unlock(&gate);
    }
    spisor_mutex_lock(&gate);
    is_plum_running = --plum_runs > 0;
    spisor_mutex_unlock(&gate);
}

static spisor_status run_action_here(void *context, const runtime_processes_run_action_argument *argument,
                                     runtime_processes_run_action_answer *answer, spisor_refusal *refusal) {
    if (strcmp(argument->plugin, "plum") == 0) {
        wait_as_plum(argument);
    }
    spisor_mutex_lock(&gate);
    spisor_status status = stand_in_run_action(context, argument, answer, refusal);
    spisor_mutex_unlock(&gate);
    return status;
}

static void expect(const char *label, int holds) {
    support_case_count++;
    if (!holds) {
        support_failf(label, "the page is\n%s", terminal.page);
    }
}

/** Tells the page until it shows the text; 0 when it never does. */
static int comes_to_show(const char *text) {
    for (int waited = 0; waited < PATIENCE; waited++) {
        terminal_tell(&terminal);
        if (terminal_shows(&terminal, text)) {
            return 1;
        }
        rest();
    }
    return 0;
}

static int comes_to_run(void) {
    for (int waited = 0; waited < PATIENCE && !read_flag(&is_plum_running); waited++) {
        rest();
    }
    return read_flag(&is_plum_running);
}

static spisor_status changed_here(void *context) {
    (void)context;
    return SPISOR_OK;
}

static void begin(const runtime_processes_definition *processes, const char *page) {
    two_connectors();
    terminal.writer.changed = changed_here;
    set_flag(&is_plum_held, 1);
    forebay_pages_open_argument argument = open_argument(&terminal.writer);
    argument.processes = processes;
    if (pages_definition()->open(NULL, &argument, &pages, &terminal.program, NULL) != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
    terminal_open(&terminal, page);
}

static int soon_after(void **thread, unsigned milliseconds, void (*run)(void *argument), void *argument) {
    return PAGES_SYSTEM_THREADS.start_after(thread, milliseconds / 200, run, argument);
}

static void begin_impatient(const runtime_processes_definition *processes) {
    two_connectors();
    most_plum_runs = 0;
    terminal.writer.changed = changed_here;
    set_flag(&is_plum_held, 1);
    pages_threads threads = PAGES_SYSTEM_THREADS;
    threads.start_after = soon_after;
    forebay_pages_open_argument argument = open_argument(&terminal.writer);
    argument.processes = processes;
    if (pages_open_with(&STAND_IN_CLOCK, &threads, &argument, &pages, &terminal.program, NULL) != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
    terminal_open(&terminal, "reach/providers");
}

static void press_again_often(void) {
    for (int pressed = 0; pressed < 50; pressed++) {
        terminal_press(&terminal, "", "r");
        rest();
    }
}

static void one_that_hangs_is_stopped_and_asked_again(const runtime_processes_definition *processes) {
    begin_impatient(processes);
    expect("it is said to hang", comes_to_show("> Plum : no answer, r asks again"));
    int stopped = read_flag(&stopped_count);
    press_again_often();
    expect("it was stopped", read_flag(&stopped_count) > stopped);
    set_flag(&is_plum_held, 0);
    expect("and answers the next time", comes_to_show("> Plum : 1 of 2 limited"));
    expect("never twice at once", read_flag(&most_plum_runs) == 1);
    close_pages_here();
}

static void one_that_ignores_being_stopped_is_waited_for(const runtime_processes_definition *processes) {
    begin_impatient(processes);
    set_flag(&is_plum_deaf, 1);
    expect("it hangs too", comes_to_show("> Plum : no answer, r asks again"));
    press_again_often();
    expect("what is waited for", comes_to_show("> Plum : stopping to ask again"));
    expect("no second one beside it", read_flag(&most_plum_runs) == 1);
    set_flag(&is_plum_held, 0);
    expect("once it ended it is asked again", comes_to_show("> Plum : 1 of 2 limited"));
    expect("still never twice at once", read_flag(&most_plum_runs) == 1);
    set_flag(&is_plum_deaf, 0);
    close_pages_here();
}

static int offered_count;

/** As a loader does: it asks what is on offer on whichever thread tells it of news. */
static spisor_status ask_at_once(void *context) {
    forebay_pages_offers_answer answer = SPISOR_INIT(forebay_pages_offers_answer);
    int count = 0;
    (void)context;
    pages_definition()->offers(NULL, pages, &answer, NULL);
    for (size_t index = 0; index < answer.provider_count; index++) {
        count += (int)answer.providers[index].model_count;
    }
    pages_definition()->release_offers_answer(NULL, &answer);
    set_flag(&offered_count, count);
    return SPISOR_OK;
}

static void what_is_on_offer_is_asked_where_it_is_told(void) {
    static forebay_pages_chooser asking;
    two_connectors();
    asking = CHOOSER;
    asking.changed = ask_at_once;
    terminal.writer.changed = changed_here;
    forebay_pages_open_argument argument = open_argument(&terminal.writer);
    argument.chooser = &asking;
    pages_definition()->open(NULL, &argument, &pages, &terminal.program, NULL);
    ask_at_once(NULL);
    for (int waited = 0; waited < PATIENCE && read_flag(&offered_count) != 3; waited++) {
        rest();
    }
    expect("all three models", read_flag(&offered_count) == 3);
    close_pages_here();
}

static void what_closing_stops_is_said_by_the_pages_opened_next(const runtime_processes_definition *processes) {
    begin(processes, "reach/provider/plum/ben");
    set_flag(&is_plum_held, 0);
    expect("the page", comes_to_show("> Pause"));
    set_flag(&is_plum_held, 1);
    services.answers[2] = (stand_in_answer){"plum", "pause", "{}", NULL};
    terminal_enter(&terminal, "action/pause");
    expect("an action runs again", comes_to_run());
    pages_definition()->close(NULL, pages);
    const forebay_pages_open_argument argument = open_argument(&terminal.writer);
    terminal.depth = 0;
    pages_definition()->open(NULL, &argument, &pages, &terminal.program, NULL);
    terminal_open(&terminal, "reach/providers");
    expect("its end is said", comes_to_show("status Pause of Plum was stopped ("));
    close_pages_here();
}

int main(void) {
    what_is_on_offer_is_asked_where_it_is_told();
    runtime_processes_definition processes = PROCESSES;
    processes.run_action = run_action_here;
    processes.open_cancel = open_cancel_here;
    processes.request_cancel = request_cancel_here;
    processes.release_cancel = release_cancel_here;

    begin(&processes, "reach/providers");
    expect("the quick one answers", comes_to_show("> Quince : 1 of 1 needs attention"));
    expect("while the late one is asked", terminal_shows(&terminal, "> Plum : asking"));
    set_flag(&is_plum_held, 0);
    expect("which then answers too", comes_to_show("> Plum : 1 of 2 limited"));

    set_flag(&is_plum_held, 1);
    services.answers[2] = (stand_in_answer){"plum", "pause", "{}", NULL};
    terminal_enter(&terminal, "item/plum/ben");
    terminal_enter(&terminal, "action/pause");
    expect("an action runs", comes_to_run() && terminal_shows(&terminal, "Running."));
    terminal_escape(&terminal);
    expect("leaving its page stops it", comes_to_show("status Pause: it was cancelled") && stopped_count == 1);
    expect("and its connector is asked again", comes_to_run());
    close_pages_here();
    expect("the end stops what still runs", stopped_count == 2 && !read_flag(&is_plum_running));
    expect("and gives every cancel back", services.open_cancels == 0);
    expect("a listing that closing stopped is no news", spisor_probe_file(kept_file) == SPISOR_FILE_MISSING);
    what_closing_stops_is_said_by_the_pages_opened_next(&processes);
    one_that_hangs_is_stopped_and_asked_again(&processes);
    one_that_ignores_being_stopped_is_waited_for(&processes);
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

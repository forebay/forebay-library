#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#include <sys/stat.h>
#endif

/** What an action came to that no page said before the pages were closed: what is kept of it, how long, and what is said. */

#include "pages_adding.h"

#define AT " (2026-12-23 12:00). "
#define NOT_SHOWN \
    "What was said then was not shown, so look whether something it started still runs, and if a setting was to be changed for it, " \
    "into the settings of its plugin.\n"
#define NEVER_RAN \
    "What was said then was not shown, so if a setting was to be changed for it, look into the settings of its plugin.\n"
#define UNNAMED "Memory ran out over what an action came to. Look at what its plugin shows before you run it again."

static int is_kept(const char *text) {
    char *kept = support_read_text(kept_file);
    int holds = kept != NULL && strstr(kept, text) != NULL;
    free(kept);
    return holds;
}

static void close_and_open(void) {
    close_at_once();
    open_again();
}

/** Every piece of the text that is `length` long is looked for. */
static int is_any_piece_kept(const char *text, size_t length) {
    char piece[64];
    for (size_t start = 0; start + length <= strlen(text); start++) {
        snprintf(piece, sizeof piece, "%.*s", (int)length, text + start);
        if (is_kept(piece)) {
            return 1;
        }
    }
    return 0;
}

typedef struct ending {
    const char *result;
    const char *failure;
    const char *said;
    const char *ended;
} ending;

static void nothing_a_plugin_said_is_kept(void) {
    static const ending ENDINGS[] = {
        {NULL, "refused SK-INVENTED-7F3A", "failed", "SK-INVENTED"},
        {NULL, "refused sk-inven...", "failed", "sk-inven"},
        {NULL, "refused sk-inv\nented-7f3a", "failed", "ented-7f3a"},
        {"{\"said\":\"Your token is tok-made-by-kiln\"}", NULL, "was done", "tok-made"},
        {"\"tok-made-by-kiln\"", NULL, "was done", "tok-made"},
        {"{\"ask\":{\"input\":\"models\",\"say\":\"tok-made-by-kiln\"}}", NULL, "was left with a question", "tok-made"}};
    for (size_t index = 0; index < sizeof ENDINGS / sizeof *ENDINGS; index++) {
        const ending *each = &ENDINGS[index];
        char said[400];
        snprintf(said, sizeof said, "status Add a service of Quince %s" AT NOT_SHOWN, each->said);
        end_undrawn(each->result, each->failure);
        close_at_once();
        expect(each->ended, is_kept("\"quince\"") && is_kept("\"add\"") && !is_kept(each->ended));
        expect("no piece of the key", !is_any_piece_kept(TYPED_KEY, 5) && !is_any_piece_kept("SK-INVENTED-7F3A", 5));
        open_again();
        expect(said, terminal_shows(&terminal, said));
        close_pages_here();
    }
}

static void what_a_left_page_did_not_say_is_said_once(void) {
    begin_adding(TYPED_KEY);
    services.meanwhile = leave_the_page;
    services.stopped_as = CANCELLED ". But the entry " TYPED_KEY " stays";
    services.answers[2] = (stand_in_answer){"quince", "add", "{}", NULL};
    terminal_enter(&terminal, "send");
    run_all_work();
    close_at_once();
    expect("nothing of its words", !is_kept("cancelled"));
    open_again();
    expect("said by the next", terminal_shows(&terminal, "status Add a service of Quince was stopped" AT NOT_SHOWN));
    close_and_open();
    expect("and by no further one", !terminal_shows(&terminal, "status") && !is_kept("quince"));
    close_pages_here();
}

static void a_refused_run_is_said_to_be_refused(void) {
    begin_adding(TYPED_KEY);
    services.answers[2] = (stand_in_answer){NULL, NULL, NULL, NULL};
    terminal_enter(&terminal, "send");
    run_all_work();
    close_and_open();
    expect("refused", terminal_shows(&terminal, "status Add a service of Quince was refused" AT NEVER_RAN));
    close_pages_here();
}

static void what_was_drawn_is_not_said_again(void) {
    end_undrawn(NULL, "no such model");
    terminal_tell(&terminal);
    close_and_open();
    expect("a problem that was seen", !terminal_shows(&terminal, "Add a service of Quince"));
    close_pages_here();
}

static void a_page_that_goes_back_at_once_has_said_nothing(void) {
    end_undrawn("{}", NULL);
    terminal.program->tell(terminal.program->context, terminal_top(&terminal));
    close_and_open();
    expect("said by the next", terminal_shows(&terminal, "status Add a service of Quince was done (2026-12-23 12:00).\n"));
    close_pages_here();
}

static void what_is_kept_stays_until_a_page_was_drawn(void) {
    end_undrawn("{}", NULL);
    close_at_once();
    terminal_begin(&terminal);
    open_pages_here();
    terminal.program->tell(terminal.program->context, "reach/providers");
    run_all_work();
    expect("read and not drawn", is_kept("quince"));
    close_at_once();
    expect("nor when they are closed so", is_kept("quince"));
    open_again();
    expect("so it is said", terminal_shows(&terminal, "Add a service of Quince was done"));
    terminal_tell(&terminal);
    expect("and gone once a page was drawn", !is_kept("quince") && terminal_shows(&terminal, "Add a service of Quince was done"));
    close_pages_here();
}

static void what_two_closings_kept_is_said_together(void) {
    end_undrawn("{}", NULL);
    close_at_once();
    char *first = support_read_text(kept_file);
    end_undrawn(NULL, "no such model");
    write_text(kept_file, first == NULL ? "" : first);
    free(first);
    close_and_open();
    expect("both, and once how to go on",
           terminal_shows(&terminal, "status Add a service of Quince was done (2026-12-23 12:00). "
                                     "Add a service of Quince failed" AT NOT_SHOWN));
    close_pages_here();
}

static void news_without_a_name_stand_beside_named_ones(void) {
    two_connectors();
    write_text(kept_file, "{\"format\":1,\"untold\":{\"1-0\":{\"ended\":\"unknown\",\"at\":1},\"2-0\":{\"plugin\":\"moss\","
                          "\"action\":\"grow\",\"ended\":\"failed\",\"at\":1798027200000}}}");
    open_again();
    expect("both", terminal_shows(&terminal, "status " UNNAMED " grow of moss failed" AT NOT_SHOWN));
    close_pages_here();
    two_connectors();
    write_text(kept_file, "{\"format\":1,\"untold\":{\"1-0\":{\"at\":1}}}");
    open_again();
    expect("alone", terminal_shows(&terminal, "status " UNNAMED "\n"));
    close_pages_here();
}

static void a_file_that_is_no_file_of_ours_stays(void) {
    enum { TOO_MANY = 9000 };
    static char large[TOO_MANY + 200];
    int length = snprintf(large, sizeof large, "{\"format\":1,\"untold\":{\"1-0\":{\"plugin\":\"moss\",\"action\":\"grow\","
                                               "\"ended\":\"failed\",\"at\":1}},\"rest\":\"");
    memset(large + length, 'x', TOO_MANY);
    snprintf(large + length + TOO_MANY, 8, "\"}");
    const char *const FILES[] = {large, "{\"format\":2,\"untold\":{\"1-0\":{\"plugin\":\"moss\",\"action\":\"grow\"}}}"};
    for (size_t index = 0; index < sizeof FILES / sizeof *FILES; index++) {
        end_undrawn("{}", NULL);
        write_text(kept_file, FILES[index]);
        close_and_open();
        char *kept = support_read_text(kept_file);
        expect("it is unread and as it was", kept != NULL && strcmp(kept, FILES[index]) == 0 && !terminal_shows(&terminal, "moss"));
        free(kept);
        close_pages_here();
    }
}

static void a_damaged_file_is_written_anew(void) {
    end_undrawn("{}", NULL);
    write_text(kept_file, "{\"format\":");
    close_and_open();
    expect("what came after is said", terminal_shows(&terminal, "Add a service of Quince was done"));
    close_pages_here();
}

static void the_oldest_go_when_there_are_too_many(void) {
    static char many[9000];
    int length = snprintf(many, sizeof many, "{\"format\":1,\"untold\":{");
    for (int index = 0; length < 8000; index++) {
        length += snprintf(many + length, sizeof many - (size_t)length,
                           "%s\"%d-0\":{\"plugin\":\"moss%d\",\"action\":\"grow\",\"ended\":\"failed\",\"at\":1}", index == 0 ? "" : ",",
                           index, index);
    }
    snprintf(many + length, sizeof many - (size_t)length, "}}");
    end_undrawn("{}", NULL);
    write_text(kept_file, many);
    close_at_once();
    char *kept = support_read_text(kept_file);
    expect("the newest stays", kept != NULL && strlen(kept) <= 8192 && is_kept("quince") && !is_kept("\"moss0\""));
    free(kept);
}

#define RUNS_ON "something it started may still run; look for it and end it yourself"

#define PLUM_RUNS_ON "{\"said\":\"Done. But " RUNS_ON "\",\"items\":[]}"
#define QUINCE_RUNS_ON "{\"said\":\"Listed. But " RUNS_ON "\",\"items\":[]}"

/** Tells the page after each piece of work, as a user sees it who presses nothing. */
static void settle_in_steps(void) {
    while (waiting_work() > 0) {
        run_next_work();
        terminal_tell(&terminal);
    }
}

static void open_in_steps(void) {
    terminal_begin(&terminal);
    open_pages_here();
    terminal_open(&terminal, "reach/providers");
    settle_in_steps();
}

static void press_nothing_special(void) {
    terminal_press(&terminal, "", "x");
    terminal_tell(&terminal);
}

static void what_a_listing_says_beside_its_items_is_said(void) {
    static const char *const ANSWERS[] = {PLUM_RUNS_ON, "\"Done. But " RUNS_ON "\"",
                                          "{\"ask\":{\"input\":\"key\",\"say\":\"Done. But " RUNS_ON "\"}}"};
    for (size_t index = 0; index < sizeof ANSWERS / sizeof *ANSWERS; index++) {
        two_connectors();
        services.answers[0].result = ANSWERS[index];
        open_again();
        expect("beneath the list", terminal_shows(&terminal, "status Plum: Done. But " RUNS_ON "\n"));
        press_nothing_special();
        expect("once", !terminal_shows(&terminal, RUNS_ON));
        close_pages_here();
    }
}

static void only_a_key_takes_away_what_was_said(void) {
    two_connectors();
    services.answers[0].result = PLUM_RUNS_ON;
    services.answers[1].result = QUINCE_RUNS_ON;
    open_in_steps();
    expect("both listings", terminal_shows(&terminal, "status Plum: Done. But " RUNS_ON ". Quince: Listed. But " RUNS_ON "\n"));
    press_nothing_special();
    expect("until a key", !terminal_shows(&terminal, "status"));
    close_pages_here();
    end_undrawn(NULL, "no such model");
    close_at_once();
    services.answers[0].result = PLUM_RUNS_ON;
    open_in_steps();
    expect("a run of before beside a listing", terminal_shows(&terminal, "status Add a service of Quince failed" AT) &&
                                                   terminal_shows(&terminal, "Plum: Done. But " RUNS_ON));
    close_pages_here();
}

static void a_left_action_is_said_beside_the_listing_after_it(void) {
    begin_adding(TYPED_KEY);
    services.meanwhile = leave_the_page;
    services.stopped_as = CANCELLED;
    services.answers[1].result = QUINCE_RUNS_ON;
    services.answers[2] = (stand_in_answer){"quince", "add", "{}", NULL};
    terminal_enter(&terminal, "send");
    settle_in_steps();
    expect("both", terminal_shows(&terminal, "status Kiln: " CANCELLED ". Quince: Listed. But " RUNS_ON "\n"));
    close_pages_here();
}

static void what_no_page_showed_outlasts_a_key(void) {
    two_connectors();
    services.answers[0].result = PLUM_RUNS_ON;
    services.answers[1].result = QUINCE_RUNS_ON;
    terminal_begin(&terminal);
    open_pages_here();
    terminal_open(&terminal, "reach/providers");
    run_next_work();
    run_next_work();
    terminal_tell(&terminal);
    run_all_work();
    press_nothing_special();
    expect("only the one that was shown is gone",
           terminal_shows(&terminal, "But " RUNS_ON "\n") && !terminal_shows(&terminal, "But " RUNS_ON ". "));
    close_pages_here();
}

static void press_again(void) {
    terminal_press(&terminal, "", "r");
    settle();
}

static void a_listing_that_says_the_same_again_is_no_news(void) {
    two_connectors();
    services.answers[0].result = "{\"said\":\"2 accounts\",\"items\":[]}";
    open_again();
    press_again();
    expect("the same", !terminal_shows(&terminal, "2 accounts"));
    services.answers[0].result = "{\"said\":\"3 accounts\",\"items\":[]}";
    press_again();
    expect("another", terminal_shows(&terminal, "status Plum: 3 accounts\n"));
    services.answers[0].result = "{\"items\":[]}";
    press_again();
    services.answers[0].result = "{\"said\":\"3 accounts\",\"items\":[]}";
    press_again();
    expect("one that came back", terminal_shows(&terminal, "status Plum: 3 accounts\n"));
    close_pages_here();
}

/** Asks again as a user who types ahead, before a page was drawn. */
static void list_unseen(const char *answer) {
    services.answers[0].result = answer;
    terminal.program->chosen(terminal.program->context, "reach/providers", "", "r");
    run_all_work();
}

static void the_same_line_stands_once(void) {
    two_connectors();
    open_again();
    list_unseen(PLUM_RUNS_ON);
    list_unseen("{\"items\":[]}");
    list_unseen(PLUM_RUNS_ON);
    terminal_tell(&terminal);
    expect("once", terminal_shows(&terminal, "status Plum: Done. But " RUNS_ON "\n"));
    close_pages_here();
}

static void ask_again_once_it_is_late(void) {
    let_time_pass();
    terminal_press(&terminal, "", "r");
}

static void a_listing_that_was_stopped_to_be_asked_again_is_no_news(void) {
    two_connectors();
    terminal_begin(&terminal);
    open_pages_here();
    services.while_listing = ask_again_once_it_is_late;
    services.stopped_as = CANCELLED;
    terminal_open(&terminal, "reach/providers");
    settle();
    expect("nothing is said", !terminal_shows(&terminal, "status"));
    close_pages_here();
}

static void no_listing_is_kept(void) {
    two_connectors();
    services.answers[0].result = PLUM_RUNS_ON;
    terminal_begin(&terminal);
    open_pages_here();
    terminal_open(&terminal, "reach/providers");
    run_all_work();
    close_at_once();
    expect("nothing is kept", spisor_probe_file(kept_file) == SPISOR_FILE_MISSING);
}

static void a_run_without_a_word_has_nothing_to_look_for(void) {
    end_undrawn("{}", NULL);
    close_and_open();
    expect("how it ended is all", terminal_shows(&terminal, "status Add a service of Quince was done (2026-12-23 12:00).\n"));
    close_pages_here();
}

static void nothing_is_kept_for_a_host_that_was_removed(void) {
    end_undrawn("{}", NULL);
    remove(registration_file);
    close_at_once();
    expect("no file", spisor_probe_file(kept_file) == SPISOR_FILE_MISSING);
}

#if !defined(_WIN32)
static void only_the_user_may_read_what_is_kept(void) {
    struct stat found;
    end_undrawn("{}", NULL);
    write_text(kept_file, "{\"format\":1,\"untold\":{}}");
    chmod(kept_file, 0644);
    close_at_once();
    expect("private", stat(kept_file, &found) == 0 && (found.st_mode & 0777) == 0600);
}
#endif

int main(void) {
    nothing_a_plugin_said_is_kept();
    what_a_left_page_did_not_say_is_said_once();
    a_refused_run_is_said_to_be_refused();
    what_was_drawn_is_not_said_again();
    a_page_that_goes_back_at_once_has_said_nothing();
    what_is_kept_stays_until_a_page_was_drawn();
    what_two_closings_kept_is_said_together();
    news_without_a_name_stand_beside_named_ones();
    a_file_that_is_no_file_of_ours_stays();
    a_damaged_file_is_written_anew();
    the_oldest_go_when_there_are_too_many();
    what_a_listing_says_beside_its_items_is_said();
    only_a_key_takes_away_what_was_said();
    a_left_action_is_said_beside_the_listing_after_it();
    what_no_page_showed_outlasts_a_key();
    a_listing_that_says_the_same_again_is_no_news();
    the_same_line_stands_once();
    a_listing_that_was_stopped_to_be_asked_again_is_no_news();
    no_listing_is_kept();
    a_run_without_a_word_has_nothing_to_look_for();
    nothing_is_kept_for_a_host_that_was_removed();
#if !defined(_WIN32)
    only_the_user_may_read_what_is_kept();
#endif
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

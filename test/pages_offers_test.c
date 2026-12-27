#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/** What the connectors offer as the program is told it, without a page and without asking them itself. */

#include "pages_orchard.h"
#include "support.h"

#include <stdarg.h>

#define PLUM_AND_QUINCE \
    "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince: quince:mill/grain=Grain/mill/grain; "

static char told[1024];

static void append(const char *format, ...) {
    size_t used = strlen(told);
    va_list parts;
    va_start(parts, format);
    vsnprintf(told + used, sizeof told - used, format, parts);
    va_end(parts);
}

/** The answer as `<name>: <id>=<name>/<model> ...; `, a provider that has not said as `<name>?; `, all after `unread ` until then. */
static const char *ask(void) {
    forebay_pages_offers_answer answer = SPISOR_INIT(forebay_pages_offers_answer);
    told[0] = '\0';
    if (pages_definition()->offers(NULL, pages, &answer, NULL) != SPISOR_OK) {
        return "refused";
    }
    append("%s", answer.is_read ? "" : "unread ");
    for (size_t index = 0; index < answer.provider_count; index++) {
        const forebay_pages_provider *provider = &answer.providers[index];
        append("%s%s", provider->name, provider->has_said ? ": " : "?");
        for (size_t model = 0; model < provider->model_count; model++) {
            append("%s=%s/%s ", provider->models[model].id, provider->models[model].name, provider->models[model].model);
        }
        if (provider->model_count > 0) {
            told[strlen(told) - 1] = '\0';
        }
        append("; ");
    }
    pages_definition()->release_offers_answer(NULL, &answer);
    if (answer.providers != NULL || answer.provider_count != 0 || answer.storage != NULL) {
        support_fail("a released answer", "is not empty");
    }
    return told;
}

static void expect(const char *label, const char *expected) {
    const char *answered = ask();
    support_case_count++;
    if (strcmp(answered, expected) != 0) {
        support_failf(label, "expected %s\nbut      %s", expected, answered);
    }
}

static void expect_changes(const char *label, int count) {
    support_case_count++;
    if (services.offers_changes != count) {
        support_failf(label, "told of %d changes, not %d", services.offers_changes, count);
    }
}

static void begin(void) {
    two_connectors();
    if (open_pages_here() != SPISOR_OK) {
        support_fail("open", "refused");
        exit(1);
    }
}

static void press_again(void) {
    terminal_open(&terminal, "reach/providers");
    terminal_press(&terminal, "", "r");
    run_all_work();
}

static void the_connectors_are_asked_without_a_page(void) {
    begin();
    expect("before anything is known", "unread ");
    expect_changes("nor told of", 0);
    expect("asked for once", "unread ");
    run_next_work();
    expect("which are on", "plum?; quince?; ");
    expect_changes("which is new", 1);
    run_next_work();
    expect("the first that answered", "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince?; ");
    expect_changes("which is new too", 2);
    run_all_work();
    expect("both", PLUM_AND_QUINCE);
    expect_changes("and the last", 3);
    support_case_count++;
    if (services.session_count != 1 || services.run_count != 2) {
        support_fail("asking what is known", "asked again");
    }
    close_pages_here();
}

static void only_what_is_new_is_told(void) {
    begin();
    ask();
    run_all_work();
    press_again();
    expect("the same", PLUM_AND_QUINCE);
    expect_changes("which is no change", 3);
    services.answers[1].result = "{\"items\":[],\"models\":[{\"id\":\"b\"}]}";
    press_again();
    expect("other models", "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince: quince:b=b/b; ");
    expect_changes("which is one", 4);
    services.answers[0] = (stand_in_answer){"plum", "list", NULL, "no line"};
    press_again();
    expect("one that fails keeps its own",
           "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince: quince:b=b/b; ");
    expect_changes("which changes nothing", 4);
    services.manifests[1] = QUINCE_MANIFEST;
    services.manifests[2] = NULL;
    press_again();
    expect("one switched off", "quince: quince:b=b/b; ");
    expect_changes("which does", 5);
    close_pages_here();
}

static void no_connector_at_all_is_news_too(void) {
    begin();
    services.manifests[1] = NULL;
    ask();
    run_all_work();
    expect("none is on", "");
    expect_changes("which was not known", 1);
    close_pages_here();
}

static void plugins_that_cannot_be_read_are_not_none(void) {
    begin();
    services.session_refusal = "the settings are damaged";
    ask();
    run_all_work();
    expect("nothing is known", "unread ");
    services.session_refusal = NULL;
    press_again();
    services.session_refusal = "the settings are damaged";
    press_again();
    expect("what was known stays", PLUM_AND_QUINCE);
    close_pages_here();
}

/** The model map knows providers by name, so what two connectors list under one is one provider's. */
static void connectors_of_one_name_are_one_provider(void) {
    begin();
    services.answers[1].result = "{\"provider\":\"plum-models\",\"items\":[],\"models\":[{\"id\":\"stone-2\",\"name\":\"Other\"},{\"id\":\"c\"}]}";
    ask();
    run_all_work();
    expect("each model once", "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2 plum-models:c=c/c; ");
    services.answers[1].result = "{\"items\":[]}";
    press_again();
    expect("one that offers none says so", "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince: ; ");
    close_pages_here();
}

/** Its models could be asked for by no id. */
static void a_name_no_id_can_hold_is_said(void) {
    begin();
    services.answers[1].result = "{\"provider\":\"mill:two\",\"items\":[],\"models\":[{\"id\":\"a\"}]}";
    terminal_open(&terminal, "reach/providers");
    run_all_work();
    terminal_tell(&terminal);
    expect("it offers nothing", "plum-models: plum-models:stone-1=Stone One/stone-1 plum-models:stone-2=stone-2/stone-2; quince?; ");
    support_case_count++;
    if (!terminal_shows(&terminal, "its models go by a name with : or /")) {
        support_failf("the page says why", "the page is\n%s", terminal.page);
    }
    close_pages_here();
}

static void what_is_missing_is_refused(void) {
    forebay_pages_offers_answer answer = SPISOR_INIT(forebay_pages_offers_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    support_case_count++;
    if (pages_definition()->offers(NULL, NULL, &answer, &refusal) != SPISOR_MALFORMED || refusal.detail == NULL) {
        support_fail("offers of no pages", "were not refused with a reason");
    }
    pages_definition()->release_refusal(NULL, &refusal);
    pages_definition()->release_offers_answer(NULL, NULL);
}

static forebay_pages_chooser quiet;

static void a_program_that_never_asks_needs_no_word(void) {
    two_connectors();
    quiet = CHOOSER;
    quiet.changed = NULL;
    forebay_pages_open_argument argument = open_argument(&terminal.writer);
    argument.chooser = &quiet;
    pages_open_with(&STAND_IN_CLOCK, &STAND_IN_THREADS, &argument, &pages, &terminal.program, NULL);
    ask();
    run_all_work();
    expect("it can still ask", PLUM_AND_QUINCE);
    expect_changes("and is told nothing", 0);
    close_pages_here();
}

int main(void) {
    the_connectors_are_asked_without_a_page();
    only_what_is_new_is_told();
    no_connector_at_all_is_news_too();
    plugins_that_cannot_be_read_are_not_none();
    connectors_of_one_name_are_one_provider();
    a_name_no_id_can_hold_is_said();
    what_is_missing_is_refused();
    a_program_that_never_asks_needs_no_word();
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

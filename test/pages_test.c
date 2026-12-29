#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pages/job.h"
#include "pages_adding.h"
#include "support.h"

static void a_late_connector_is_asked_while_the_page_stands(void) {
    begin("reach/providers");
    expect("a page stands before anything was read", terminal_shows(&terminal, "# Providers") && services.session_count == 0);
    run_next_work();
    terminal_tell(&terminal);
    expect("the cursor begins on the first of them", strcmp(terminal.cursor, "connector/plum") == 0);
    expect("both are asked", terminal_shows(&terminal, "> Plum : asking") && terminal_shows(&terminal, "> Quince : asking"));
    expect("a plugin that reaches nothing is not listed", !terminal_shows(&terminal, "Hedge"));
    snprintf(terminal.cursor, sizeof terminal.cursor, "connector/quince");
    run_next_work();
    terminal_tell(&terminal);
    const int plum_first = terminal_shows(&terminal, "> Plum : 1 of 2 limited") || terminal_shows(&terminal, "> Quince : 1 of 1");
    expect("one answered and the other is still asked", plum_first && terminal_shows(&terminal, "asking"));
    expect("the cursor stays on its row", strcmp(terminal.cursor, "connector/quince") == 0);
    settle();
    expect("both answered", !terminal_shows(&terminal, "asking") && strcmp(terminal.cursor, "connector/quince") == 0);
    expect("its services stand below it", terminal_shows(&terminal, ">   Mill : the key was refused"));
    expect("the page is told anew after each", terminal.changes >= 3);
    expect("an action gets the user's environment", strcmp(services.last_environment, "ORCHARD=north orchard-loader") == 0);
    close_pages_here();
}

static void a_limit_says_until_when(void) {
    begin("reach/accounts");
    settle();
    expect("an account, whose it is and until when", terminal_shows(&terminal, "> ada@plum.example : Plum : until 13:30\n"));
    expect("beneath the page too, where no narrow window cuts it",
           terminal_shows(&terminal, "    about Limited until 13:30\n"));
    expect("what a login is said to be", terminal_shows(&terminal, "> ben@plum.example : Plum : signed in"));
    now_told = 1798032600000.0;
    terminal_tell(&terminal);
    expect("a limit that ended", terminal_shows(&terminal, "> ada@plum.example : Plum : limit over\n    about Its limit is over\n"));
    now_told = NOON;
    terminal_enter(&terminal, "item/plum/ada");
    expect("an account leads to its page", strcmp(terminal_top(&terminal), "reach/provider/plum/ada") == 0);
    expect("which says the limit too", terminal_shows(&terminal, "Limited until 13:30"));
    expect("offers what its state allows", terminal_shows(&terminal, "> Pause") && !terminal_shows(&terminal, "Resume"));
    expect("counts its models", terminal_shows(&terminal, "Offers 1 model."));
    close_pages_here();
}

static void a_failing_connector_is_said(void) {
    begin("reach/providers");
    services.answers[0] = (stand_in_answer){"plum", "list", NULL, "the store is damaged"};
    services.answers[1] = (stand_in_answer){"quince", "services", "{\"other\":1}", NULL};
    settle();
    expect("why it failed", terminal_shows(&terminal, "> Plum : does not answer: the store is damaged"));
    expect("an answer that is none", terminal_shows(&terminal, "> Quince : does not answer: its answer lists nothing this page can read"));
    services.answers[0].result = PLUM_LISTING;
    terminal_press(&terminal, "", "r");
    settle();
    expect("a reason stands in full beneath the page",
           terminal_shows(&terminal, "    about Does not answer: its answer lists nothing this page can read\n"));
    expect("asked again", terminal_shows(&terminal, "> Plum : 1 of 2 limited"));
    close_pages_here();
    begin("reach/providers");
    services.session_refusal = "the settings are damaged";
    settle();
    expect("plugins that cannot be read are not taken for none",
           terminal_shows(&terminal, "could not be read: the settings are damaged. To do: look at it") &&
               !terminal_shows(&terminal, "No plugin"));
    close_pages_here();
}

static void a_connector_is_asked_once_at_a_time(void) {
    begin("reach/providers");
    run_next_work();
    terminal_tell(&terminal);
    for (int pressed = 0; pressed < 5; pressed++) {
        terminal_press(&terminal, "", "r");
        run_work(&work[0]);
        terminal_tell(&terminal);
    }
    expect("no second question beside one that waits", waiting_work() == 2);
    run_next_work();
    services.answers[0].result = "{\"items\":[]}";
    services.answers[1].result = "{\"items\":[]}";
    settle();
    expect("what was asked for meanwhile is asked afterwards", terminal_shows(&terminal, "> Plum : on, nothing added yet") &&
                                                                   terminal_shows(&terminal, "> Quince : on, nothing added yet"));
    expect("and once only", services.run_count == 4);
    close_pages_here();
}

static void begin_with_keys(const char *page) {
    begin(page);
    services.answers[1].result = KEYED_LISTING;
    settle();
}

static void every_account_has_a_row(void) {
    begin_with_keys("reach/accounts");
    expect("one that is free", terminal_shows(&terminal, "> Account 1 : Mill : key saved : saved\n"));
    expect("one that is limited", terminal_shows(&terminal, "> Account 2 (work) : Mill : until 13:30 : saved\n"));
    expect("one without a name or a key", terminal_shows(&terminal, "> 3 : Mill : set one : missing\n"));
    expect("the service has no row beside them", !terminal_shows(&terminal, "> Mill"));
    expect("one that is an account itself", terminal_shows(&terminal, "> eve : Quince : paused : signed in\n"));
    expect("accounts that are no list", terminal_shows(&terminal, "> shed : Quince : added : none\n"));
    expect("a connector that says nothing of keys", terminal_shows(&terminal, "> ben@plum.example : Plum : signed in : \n"));
    expect("the key goes first, then whose it is", terminal_shows(&terminal, "| Of, goes 1\n") &&
                                                      terminal_shows(&terminal, "| How it stands, goes 0\n| Key, goes 2\n"));
    expect("both stand beneath, where no narrow window cuts them",
           terminal_shows(&terminal, "    about Limited until 13:30\nKey saved\nMill, Quince\n"));
    expect("what the plugin said of a missing key is not said again in other words",
           terminal_shows(&terminal, ": set one : missing\n    about Mill, Quince\nTo do: set its key\n"));
    expect("what is said already is not said twice", terminal_shows(&terminal, ": key saved : saved\n    about Mill, Quince\n"));
    expect("a word that is none is not shown", terminal_shows(&terminal, "> odd : Quince : paused : \n") &&
                                                  strstr(terminal.everything, TYPED_KEY) == NULL);
    terminal_enter(&terminal, "account/quince/mill/2");
    expect("an account leads to its own page", strcmp(terminal_top(&terminal), "reach/account/quince/mill/2") == 0);
    terminal_escape(&terminal);
    terminal_enter(&terminal, "item/quince/eve");
    expect("one that is an account itself to its service", strcmp(terminal_top(&terminal), "reach/provider/quince/eve") == 0);
    expect("which says that a login is there", terminal_shows(&terminal, "Paused: by you\nKey: signed in\n"));
    close_pages_here();
}

static void the_accounts_of_a_service_lead_onwards(void) {
    begin_with_keys("reach/provider/quince/mill");
    expect("a service says nothing of a key beside its accounts",
           terminal_shows(&terminal, "Account 1 answers next.\n") && !terminal_shows(&terminal, "Key"));
    expect("but how many it has", terminal_shows(&terminal, "> Its 3 accounts\n"));
    terminal_enter(&terminal, "accounts");
    expect("and leads to them", strcmp(terminal_top(&terminal), "reach/accounts/quince/mill") == 0);
    expect("to them alone", terminal.row_count == 3 && terminal_shows(&terminal, "# Accounts of Mill\n"));
    expect("without saying whose each is", !terminal_shows(&terminal, "| Of"));
    terminal_enter(&terminal, "account/quince/mill/3");
    expect("one of them leads to its page", strcmp(terminal_top(&terminal), "reach/account/quince/mill/3") == 0);
    expect("which says how it stands and what to do",
           terminal_shows(&terminal, "# 3\n") && terminal_shows(&terminal, "Set one\nKey: missing\nTo do: set its key\n"));
    expect("and leads back in no circle", !terminal_shows(&terminal, "accounts\n"));
    expect("what can be done begins at its service", terminal_shows(&terminal, "are not told which account you chose"));
    terminal_enter(&terminal, "action/set-key");
    expect("an action begins there", strcmp(terminal_top(&terminal), "reach/action") == 0);
    close_pages_here();
}

typedef struct own_page {
    const char *listing;
    const char *listed;
    const char *shown;
} own_page;

static void a_page_of_its_own_says_the_key_and_why_it_is_paused(void) {
    static const own_page PAGES[] = {
        {"{\"items\":[{\"id\":\"eve\",\"state\":\"ready\",\"said\":\"3 of 5 requests left\",\"credential\":\"key\"}]}",
         ">   eve : 3 of 5 requests left\n", "3 of 5 requests left\nKey: saved\n"},
        {"{\"items\":[{\"id\":\"eve\",\"state\":\"paused\",\"said\":\"paused; its keys are locked\",\"fix\":\"wait\"}]}",
         ">   eve : paused\n", "Paused; its keys are locked\nTo do: wait\n"},
        {"{\"items\":[{\"id\":\"eve\",\"state\":\"paused\",\"said\":\"its keys are locked\"}]}",
         ">   eve : paused\n", "Paused: its keys are locked\n"},
        {"{\"items\":[{\"id\":\"eve\",\"state\":\"paused\",\"said\":\"paused\",\"credential\":\"none\"}]}",
         ">   eve : paused\n", "Paused\nKey: none\n"}};
    for (size_t index = 0; index < sizeof PAGES / sizeof *PAGES; index++) {
        begin("reach/providers");
        services.answers[1].result = PAGES[index].listing;
        settle();
        expect("a list says it in short", terminal_shows(&terminal, PAGES[index].listed));
        terminal_enter(&terminal, "item/quince/eve");
        expect("its page in full", terminal_shows(&terminal, PAGES[index].shown));
        close_pages_here();
    }
}

static void an_account_that_is_gone_leaves_its_page(void) {
    begin_with_keys("reach/accounts/quince/mill");
    terminal_enter(&terminal, "account/quince/mill/2");
    services.answers[1].result = "{\"items\":[{\"id\":\"mill\",\"state\":\"ready\"}]}";
    terminal_press(&terminal, "action/set-key", "r");
    settle();
    terminal_follow(&terminal);
    expect("its page and that of the accounts", strcmp(terminal_top(&terminal), "reach/accounts/quince/mill") != 0 &&
                                                    strcmp(terminal_top(&terminal), "reach/account/quince/mill/2") != 0);
    close_pages_here();
}

static void ids_with_slashes_are_told_apart(void) {
    begin("reach/accounts");
    services.answers[1].result = "{\"items\":[{\"id\":\"a\",\"accounts\":[{\"id\":\"b/c\",\"label\":\"First\"}]},"
                                 "{\"id\":\"a/b\",\"accounts\":[{\"id\":\"c\",\"label\":\"Second\"}]},"
                                 "{\"id\":\"a%2Fb\",\"accounts\":[{\"id\":\"c\",\"label\":\"Third\"}]}]}";
    settle();
    static const char *const ROWS[] = {"account/quince/a/b/c", "account/quince/a%2Fb/c", "account/quince/a%252Fb/c"};
    static const char *const TITLES[] = {"# First\n", "# Second\n", "# Third\n"};
    for (size_t index = 0; index < sizeof ROWS / sizeof *ROWS; index++) {
        expect("each has its row", terminal_has_row(&terminal, ROWS[index]));
        terminal_enter(&terminal, ROWS[index]);
        expect("and its page", terminal_shows(&terminal, TITLES[index]));
        terminal_escape(&terminal);
    }
    close_pages_here();
}

static void an_entry_that_is_no_account_hides_no_other(void) {
    static const char LISTING[] = "{\"items\":[{\"id\":\"mill\",\"label\":\"Mill\",\"accounts\":[7,{\"id\":\"1\",\"label\":\"First\"},"
                                  "\"" TYPED_KEY "\",{\"id\":\"2\",\"label\":\"Second\"},null]}]}";
    begin("reach/accounts");
    services.answers[1].result = LISTING;
    settle();
    expect("each account has its row", terminal_has_row(&terminal, "account/quince/mill/1") && terminal_has_row(&terminal, "account/quince/mill/2"));
    expect("and what is none has none", terminal.row_count == 4 && !terminal_shows(&terminal, TYPED_KEY));
    close_pages_here();
    begin("reach/provider/quince/mill");
    services.answers[1].result = LISTING;
    settle();
    expect("nor is it counted", terminal_shows(&terminal, "Its 2 accounts"));
    close_pages_here();
}

#define MANY_ACCOUNTS 8000

static char many_accounts[MANY_ACCOUNTS * 32];

static void list_many_accounts(void) {
    size_t length = (size_t)snprintf(many_accounts, sizeof many_accounts, "{\"items\":[{\"id\":\"mill\",\"accounts\":[");
    for (int index = 0; index < MANY_ACCOUNTS; index++) {
        length += (size_t)snprintf(many_accounts + length, sizeof many_accounts - length, "%s{\"id\":\"%d\"}",
                                   index == 0 ? "" : ",", index);
    }
    snprintf(many_accounts + length, sizeof many_accounts - length, "]}]}");
    services.answers[1].result = many_accounts;
}

static void a_long_list_of_accounts_ends_and_says_so(void) {
    static const char *const PAGES[] = {"reach/accounts", "reach/accounts/quince/mill"};
    static const char *const SHOWN[] = {"The first 500 of 8002 are shown, and the search finds no other.\n| Account",
                                       "The first 500 of 8000 are shown, and the search finds no other.\n| Account"};
    for (size_t index = 0; index < sizeof PAGES / sizeof *PAGES; index++) {
        begin(PAGES[index]);
        list_many_accounts();
        settle();
        expect("the first of them", terminal.row_count == 500);
        expect("above them that there are more", terminal_shows(&terminal, SHOWN[index]));
        close_pages_here();
    }
}

static void a_pick_says_the_size_and_the_key(void) {
    begin_with_keys("reach/pick/main");
    expect("in columns", terminal_shows(&terminal, "> grain : Mill : Account 1 answers next. : 128000 : saved\n"));
    expect("a size nobody said", terminal_shows(&terminal, "> husk : eve : paused :  : signed in\n"));
    expect("the key goes before the size", terminal_shows(&terminal, "| Tokens at once, goes 3\n| Key, goes 4\n"));
    expect("the size beneath, where no narrow window cuts it, and the plugin's own words alone",
           terminal_shows(&terminal, "    about Account 1 answers next.\ngrain, Mill, 128000 tokens at once\n"));
    expect("the key beneath where the plugin has none", terminal_shows(&terminal, "Signed in\nhusk, eve\n"));
    close_pages_here();
}

static void a_pick_says_beneath_that_a_key_is_missing(void) {
    begin("reach/pick/main");
    services.answers[1].result =
        "{\"items\":[{\"id\":\"kiln\",\"state\":\"ready\",\"said\":\"3 of 5 requests left\",\"credential\":\"missing\"},"
        "{\"id\":\"shed\",\"state\":\"problem\",\"said\":\"set its key\",\"credential\":\"missing\"},"
        "{\"id\":\"barn\",\"state\":\"problem\",\"credential\":\"missing\"}],"
        "\"models\":[{\"id\":\"clay\",\"item\":\"kiln\"},{\"id\":\"wood\",\"item\":\"shed\"},{\"id\":\"hay\",\"item\":\"barn\"}]}";
    settle();
    expect("beside words about something else",
           terminal_shows(&terminal, "    about 3 of 5 requests left\nA key or sign-in is missing\nclay, kiln\n"));
    expect("not beside the words of a problem", terminal_shows(&terminal, "    about Set its key\nwood, shed\n"));
    expect("but where a problem has none",
           terminal_shows(&terminal, "    about Needs attention\nA key or sign-in is missing\nhay, barn\n"));
    close_pages_here();
}

static void what_a_connector_has_problems_with_is_said(void) {
    begin("reach/providers");
    services.answers[1].result = "{\"items\":[{\"id\":\"mill\",\"state\":\"ready\"}],"
                                 "\"problems\":[\"a kept key could not be read\",7,\"\",\"its limit is no number\"]}";
    settle();
    expect("above the list, each on a line of its own",
           terminal_shows(&terminal, "Quince: a kept key could not be read\nQuince: its limit is no number\n| Provider"));
    expect("and hides no service", terminal_shows(&terminal, ">   mill : added\n"));
    close_pages_here();
    begin("reach/providers");
    services.answers[1].result = "{\"items\":[],\"problems\":\"no list\"}";
    settle();
    expect("nothing of what is no list", !terminal_shows(&terminal, "no list"));
    close_pages_here();
}

static void what_is_not_said_leaves_the_pages_as_they_were(void) {
    begin("reach/accounts");
    settle();
    expect("no column for keys", !terminal_shows(&terminal, "| Key"));
    close_pages_here();
    begin("reach/pick/main");
    settle();
    expect("nor where a model is picked", !terminal_shows(&terminal, "| Key") && !terminal_shows(&terminal, "at once"));
    close_pages_here();
    begin("reach/provider/quince/mill");
    settle();
    expect("nor accounts to go to", !terminal_shows(&terminal, "account") && !terminal_shows(&terminal, "sign-in"));
    close_pages_here();
}

static char many_models[80000];

static void list_many_models(void) {
    size_t length = (size_t)snprintf(many_models, sizeof many_models,
                                     "{\"items\":[{\"id\":\"mill\",\"label\":\"Mill\",\"state\":\"ready\",\"said\":\"key saved\"},"
                                     "{\"id\":\"forge\",\"label\":\"Forge\",\"state\":\"limited\"}],\"models\":[");
    for (int index = 0; index < 398; index++) {
        length += (size_t)snprintf(many_models + length, sizeof many_models - length,
                                   "%s{\"id\":\"m/%d\",\"name\":\"Grain %03d\",\"item\":\"%s\"}", index == 0 ? "" : ",", index,
                                   index, index < 300 ? "mill" : "forge");
    }
    snprintf(many_models + length, sizeof many_models - length, "]}");
    services.answers[1].result = many_models;
}

static void many_models_are_searched(void) {
    begin("reach/pick/main");
    list_many_models();
    settle();
    expect("all of them", terminal.row_count == 400 && terminal_shows(&terminal, "search models"));
    expect("the service goes before how it stands",
           terminal_shows(&terminal, "| Service, goes 2\n") && terminal_shows(&terminal, "| How it stands, goes 1\n"));
    expect("both stand beneath, however short", terminal_shows(&terminal, "    about Key saved\nm/1, Mill\n"));
    expect("by name", terminal_found(&terminal, "Grain 217") == 1);
    expect("by service", terminal_found(&terminal, "Forge") == 98 && terminal_found(&terminal, "Mill") == 300);
    expect("how the service stands", terminal_shows(&terminal, "> Grain 001 : Mill : key saved"));
    expect("no size is made up", !terminal_shows(&terminal, "Tokens at once"));
    close_pages_here();
    begin("reach/pick/main");
    services.answers[1].result = "{\"items\":[],\"models\":[{\"id\":\"a\",\"context\":128000},{\"id\":\"b\"}]}";
    settle();
    expect("a size that was said", terminal_shows(&terminal, "> a : Quince : its plugin does not say : 128000\n"));
    expect("and one that was not", terminal_shows(&terminal, "> b : Quince : its plugin does not say : \n"));
    close_pages_here();
    begin("reach/pick/main");
    services.answers[1].result = "{\"items\":[],\"models\":[{\"id\":\"a\",\"context\":9007199254740991},{\"id\":\"b\",\"context\":1e47},{\"id\":\"c\",\"context\":1e300}]}";
    settle();
    expect("the largest a number counts to", terminal_shows(&terminal, "> a : Quince : its plugin does not say : 9007199254740991\n"));
    expect("and none past it", terminal_shows(&terminal, "> b : Quince : its plugin does not say : \n") &&
                                   terminal_shows(&terminal, "> c : Quince : its plugin does not say : \n") && !terminal_shows(&terminal, "b, Quince, 1"));
    close_pages_here();
}

static void a_pick_is_told_once(void) {
    begin("reach/pick/main");
    settle();
    terminal.program->chosen(terminal.program->context, "reach/pick/main", "model/plum/stone-1", "enter");
    terminal.program->chosen(terminal.program->context, "reach/pick/main", "model/plum/stone-2", "enter");
    expect("one answer", services.chosen_count == 1 && strcmp(services.chosen, "main plum-models:stone-1, Stone One, plum-models stone-1") == 0);
    terminal_follow(&terminal);
    expect("and the page is left", terminal.depth == 0);
    terminal_open(&terminal, "reach/pick/other");
    terminal_escape(&terminal);
    terminal.program->chosen(terminal.program->context, "reach/pick/other", "model/plum/stone-1", "enter");
    settle();
    expect("nothing after Esc", services.chosen_count == 1);
    services.chooser_status = SPISOR_REFUSED;
    terminal_open(&terminal, "reach/pick/main");
    terminal_enter(&terminal, "model/quince/mill/grain");
    expect("a choice that was not taken is said", terminal_shows(&terminal, "status That choice was not taken") &&
                                                      strcmp(services.chosen, "main quince:mill/grain, Grain, quince mill/grain") == 0);
    close_pages_here();
}

static void an_action_on_an_item(void) {
    begin("reach/provider/plum/ada");
    expect("a page opened first waits for its connector", terminal.depth == 1);
    settle();
    terminal_enter(&terminal, "action/remove");
    expect("asks first, standing on No", terminal_shows(&terminal, "Remove this account?") && strcmp(terminal.cursor, "no") == 0);
    terminal_enter(&terminal, "no");
    expect("No runs nothing", services.last_action[0] == '\0' && strcmp(terminal_top(&terminal), "reach/provider/plum/ada") == 0);
    services.answers[2] = (stand_in_answer){"plum", "remove", "{\"said\":\"Signed out.\"}", NULL};
    services.answers[0].result = "{\"items\":[]}";
    terminal_enter(&terminal, "action/remove");
    terminal_enter(&terminal, "yes");
    expect("it runs", terminal_shows(&terminal, "Running."));
    run_next_work();
    terminal_tell(&terminal);
    expect("it got the item", strcmp(services.last_input, "{\"account\":\"ada\"}") == 0);
    expect("what it said", strstr(terminal.everything, "status Remove the account: Signed out.") != NULL);
    settle();
    expect("the page of what is gone is left", terminal.depth == 0);
    close_pages_here();
}

static void leaving_stops_an_action(void) {
    begin("reach/provider/plum/ben");
    settle();
    services.answers[2] = (stand_in_answer){"plum", "pause", "{}", NULL};
    terminal_enter(&terminal, "action/pause");
    expect("an action without a question runs at once", terminal_shows(&terminal, "Running."));
    terminal_escape(&terminal);
    expect("left", strcmp(terminal_top(&terminal), "reach/provider/plum/ben") == 0);
    settle();
    expect("it never ran, and that is said",
           services.last_action[0] == '\0' && terminal_shows(&terminal, "status Stopped before it finished."));
    close_pages_here();
    expect("every cancel is given back", services.open_cancels == 0);
}

static void a_key_is_never_shown(void) {
    begin("reach/add");
    settle();
    services.reach = "https://kiln.example";
    services.adds_reach = 1;
    expect("what is ready", terminal_shows(&terminal, "> Kiln : fast"));
    terminal_enter(&terminal, "ready/quince/add/kiln");
    expect("what to know first", terminal_shows(&terminal, "Kiln keeps what you send for a day.") &&
                                     terminal_shows(&terminal, "Make a key: https://kiln.example/keys"));
    expect("only what is open is asked", terminal_shows(&terminal, "secret Key []") && !terminal_shows(&terminal, "Short name"));
    terminal_fill(&terminal, "key", TYPED_KEY);
    terminal_tell(&terminal);
    expect("a held key is only said to be there", terminal_shows(&terminal, "secret Key [held]"));
    terminal_enter(&terminal, "send");
    settle();
    expect("asks where it may send", terminal_shows(&terminal, "https://kiln.example") && strcmp(terminal.cursor, "no") == 0);
    services.answers[2] = (stand_in_answer){"quince", "add", NULL, "the service refused " TYPED_KEY " as a key"};
    terminal_enter(&terminal, "yes");
    settle();
    expect("why it failed, without the key", terminal_shows(&terminal, "status the service refused <key> as a key"));
    expect("what was typed is kept", terminal_shows(&terminal, "secret Key [held]"));
    expect("the action got it", strstr(services.last_input, "\"key\":\"" TYPED_KEY "\"") != NULL &&
                                    strcmp(services.last_approved, "https://kiln.example") == 0);
    services.answers[2].result = "{\"ask\":{\"input\":\"models\",\"say\":\"With " TYPED_KEY " it offers\","
                                 "\"choices\":[{\"value\":{\"id\":\"clay\"},\"label\":\"Clay " TYPED_KEY "\",\"marked\":true},"
                                 "{\"value\":\"ash\",\"label\":\"Ash\"}]}}";
    terminal_enter(&terminal, "send");
    settle();
    expect("choices", terminal_shows(&terminal, "> [x] Clay <key>") && terminal_shows(&terminal, "> [ ] Ash"));
    terminal_enter(&terminal, "choice/1");
    expect("one more taken", terminal_shows(&terminal, "> [x] Ash"));
    services.answers[2].result = "{\"said\":\"Saved " TYPED_KEY ".\"}";
    terminal_enter(&terminal, "send");
    settle();
    expect("the choices as they were given", strstr(services.last_input, "\"models\":[{\"id\":\"clay\"},\"ash\"]") != NULL);
    expect("agreed once is enough", services.reach_count == 3);
    expect("done", strcmp(terminal_top(&terminal), "reach/add") == 0 && terminal_shows(&terminal, "Kiln: Saved <key>."));
    expect("the key is nowhere", strstr(terminal.everything, TYPED_KEY) == NULL);
    close_pages_here();
}

#define ASKS_FOR_MODELS "{\"ask\":{\"input\":\"models\",\"say\":\"Which\""
#define ONE_CHOICE ",\"choices\":[{\"value\":\"clay\",\"label\":\"Clay\",\"marked\":true}]}}"

static void what_a_field_does_not_show_is_not_sent(void) {
    begin_adding(TYPED_KEY);
    answer_adding(ASKS_FOR_MODELS ONE_CHOICE, NULL);
    answer_adding(NULL, "no such model");
    terminal_enter(&terminal, "type");
    int before = services.run_count;
    terminal_enter(&terminal, "send");
    settle();
    expect("typing instead begins empty", services.run_count == before &&
                                             terminal_shows(&terminal, "problem This is still empty."));
    close_pages_here();
    begin_adding(TYPED_KEY);
    answer_adding(ASKS_FOR_MODELS ONE_CHOICE, NULL);
    answer_adding(ASKS_FOR_MODELS "}}", NULL);
    before = services.run_count;
    terminal_enter(&terminal, "send");
    settle();
    expect("asked again begins empty", services.run_count == before &&
                                             terminal_shows(&terminal, "problem This is still empty."));
    close_pages_here();
}

static void a_key_is_found_as_plugins_change_it(void) {
    begin_adding(" " TYPED_KEY " ");
    answer_adding(NULL, "refused " TYPED_KEY);
    expect("a key without the spaces around it", terminal_shows(&terminal, "status refused <key>\n"));
    answer_adding("{\"ask\":{\"input\":\"key\",\"say\":\"" TYPED_KEY " is no key\"}}", NULL);
    expect("a key asked for again is not held", terminal_shows(&terminal, "<key> is no key\nsecret Key []"));
    terminal_fill(&terminal, "key", "sk-another");
    terminal_tell(&terminal);
    expect("an earlier key stays out of what is said", terminal_shows(&terminal, "<key> is no key\nsecret Key [held]"));
    expect("no key is anywhere", strstr(terminal.everything, TYPED_KEY) == NULL);
    close_pages_here();
}

static void a_key_goes_with_the_run_it_was_for(void) {
    begin_adding(TYPED_KEY);
    services.answers[2] = (stand_in_answer){"quince", "add", "{}", NULL};
    terminal_enter(&terminal, "send");
    run_next_work();
    terminal_tell(&terminal);
    const queued_work *run = &work[0];
    while (run->run == NULL || run->is_run) {
        run++;
    }
    const pages_job *job = run->argument;
    expect("the run holds the key until it is made", strstr(job->input, TYPED_KEY) != NULL);
    run_next_work();
    expect("and no longer, whatever page is seen", job->input == NULL && strstr(services.last_input, TYPED_KEY) != NULL);
    close_pages_here();
}

static void an_action_that_was_too_quick_to_stop(void) {
    begin("reach/provider/plum/ben");
    settle();
    services.answers[2] = (stand_in_answer){"plum", "pause", "{}", NULL};
    services.meanwhile = leave_the_page;
    terminal_enter(&terminal, "action/pause");
    settle();
    expect("what was done all the same is said", terminal_shows(&terminal, "status It was done already when it was to be stopped."));
    close_pages_here();
}

#define STAYS "what it added stays there, since it is locked; take it out yourself"

static void expect_beneath(const char *label, const char *said) {
    expect(label, strcmp(terminal_top(&terminal), "reach/add") == 0 && terminal_shows(&terminal, said));
    expect("the key is nowhere", strstr(terminal.everything, TYPED_KEY) == NULL);
    close_pages_here();
}

static void what_a_left_action_came_to_is_said(void) {
    leave_adding("{}", NULL, CANCELLED ". But " STAYS);
    expect_beneath("stopped", "status Kiln: " CANCELLED ". But " STAYS "\n");
    leave_adding(NULL, "refused " TYPED_KEY, NULL);
    expect_beneath("failed", "status Kiln: refused <key>\n");
    leave_adding("{\"said\":\"Saved " TYPED_KEY ". But " STAYS "\"}", NULL, NULL);
    expect_beneath("done", "status It was done already when it was to be stopped. Kiln: Saved <key>. But " STAYS "\n");
    leave_adding("{\"ask\":{\"input\":\"models\",\"say\":\"Which. But " STAYS "\"}}", NULL, NULL);
    expect_beneath("asking on", "status Kiln was left with a question: Which. But " STAYS "\n");
}

static void a_refusal_after_its_page_was_left_is_said(void) {
    begin_adding(TYPED_KEY);
    services.meanwhile = leave_the_page;
    services.answers[2] = (stand_in_answer){NULL, NULL, NULL, NULL};
    terminal_enter(&terminal, "send");
    settle();
    expect_beneath("refused", "status Kiln: there is no such action\n");
}

static void an_answer_that_is_a_text_is_said(void) {
    begin_adding(TYPED_KEY);
    answer_adding("\"Saved. But " STAYS "\"", NULL);
    expect_beneath("a text", "status Kiln: Saved. But " STAYS "\n");
}

static void what_is_said_of_a_left_action_waits_for_a_page(void) {
    begin_adding(TYPED_KEY);
    services.meanwhile = leave_the_page;
    services.stopped_as = CANCELLED;
    services.answers[2] = (stand_in_answer){"quince", "add", "{}", NULL};
    terminal_enter(&terminal, "send");
    run_all_work();
    terminal.program->chosen(terminal.program->context, "reach/add", "", "enter");
    terminal_tell(&terminal);
    expect("a key pressed before it was seen", terminal_shows(&terminal, "status Kiln: " CANCELLED "\n"));
    terminal.program->chosen(terminal.program->context, "reach/add", "", "enter");
    terminal_tell(&terminal);
    expect("and once only", !terminal_shows(&terminal, CANCELLED));
    close_pages_here();
}

static void what_was_not_drawn_is_said_once_its_page_is_left(void) {
    end_undrawn(NULL, "no such model");
    terminal_escape(&terminal);
    expect("on the page beneath", terminal_shows(&terminal, "status Kiln: no such model\n"));
    close_pages_here();
    end_undrawn("{\"said\":\"Saved.\"}", NULL);
    terminal.program->chosen(terminal.program->context, terminal_top(&terminal), "", "enter");
    terminal_tell(&terminal);
    terminal_tell(&terminal);
    expect("after a key too", terminal_shows(&terminal, "status Kiln: Saved.\n"));
    close_pages_here();
}

static void a_page_opened_first_says_what_is_wrong(void) {
    begin("reach/provider/plum/ada");
    services.session_refusal = "the settings are damaged";
    settle();
    expect("why there is nothing", terminal.depth == 1 && terminal_shows(&terminal, "could not be read: the settings are damaged"));
    close_pages_here();
}

static void a_form_says_what_is_empty(void) {
    begin("reach/add");
    settle();
    terminal_enter(&terminal, "action/quince/add");
    expect("a choice is not made for the user", terminal_shows(&terminal, "field Format [] /not chosen /round /flat"));
    terminal_fill(&terminal, "name", "cellar");
    terminal_enter(&terminal, "send");
    expect("what is empty", terminal_shows(&terminal, "field Address []\n    problem This is still empty."));
    expect("what was typed", terminal_shows(&terminal, "field Short name [cellar]\n"));
    expect("an optional one is not missed", terminal_shows(&terminal, "help empty for a server that checks none; may be left empty\n") &&
                                                services.run_count == 2 && services.reach_count == 0);
    terminal_escape(&terminal);
    terminal_enter(&terminal, "action/quince/add");
    expect("a form that was left is forgotten", terminal_shows(&terminal, "field Short name []"));
    close_pages_here();
}

static void an_action_asks_one_thing_more(void) {
    begin("reach/add");
    settle();
    services.answers[2] = (stand_in_answer){"plum", "login",
                                            "{\"ask\":{\"input\":\"code\",\"say\":\"Paste the code\",\"url\":\"https://plum.example/in\"}}",
                                            NULL};
    terminal_enter(&terminal, "action/plum/login");
    settle();
    expect("what is asked", terminal_shows(&terminal, "Paste the code\nhttps://plum.example/in\nfield Code []"));
    services.answers[2].result = "{}";
    terminal_fill(&terminal, "code", "1234");
    terminal_enter(&terminal, "send");
    settle();
    expect("it ran again with it", strcmp(services.last_input, "{\"code\":\"1234\"}") == 0);
    expect("done", terminal_shows(&terminal, "status Sign in at Plum: done\n"));
    services.answers[2].result = "{\"ask\":{\"input\":\"unknown\"}}";
    terminal_enter(&terminal, "action/plum/login");
    settle();
    expect("what cannot be given is refused", terminal_shows(&terminal, "asks for something it does not declare"));
    close_pages_here();
}

static void plugins_that_are_not_on_lead_to_their_page(void) {
    begin("reach/providers");
    services.problems = "[{\"id\":\"catalog\"},{\"id\":\"fig\",\"detail\":\"d\",\"fix\":\"f\"}]";
    settle();
    expect("plugins that cannot run", terminal_shows(&terminal, "> Plugins that are on and cannot run : 1"));
    terminal_enter(&terminal, "add");
    expect("one that would reach more", terminal_shows(&terminal, "> Pear : its plugin is not on yet\n>   Oven : its plugin is not on yet"));
    expect("not one that would not", !terminal_shows(&terminal, "moss"));
    int before = services.session_count;
    terminal.program->chosen(terminal.program->context, "reach/add", "plugin/pear/oven", "enter");
    expect("its page", strcmp(terminal.going, "own/plugin/pear") == 0);
    terminal.is_going = 0;
    terminal_tell(&terminal);
    settle();
    expect("read again on the way back", services.session_count == before + 1);
    close_pages_here();
}

static void expect_time(const char *label, size_t index, const char *shown, const char *wanted) {
    support_case_count++;
    if ((shown == NULL) != (wanted == NULL) || (shown != NULL && strcmp(shown, wanted) != 0)) {
        support_failf(label, "case %zu is %s", index, shown == NULL ? "none" : shown);
    }
}

static void times_are_the_users(void) {
    static const struct {
        double until;
        const char *shown;
        const char *in_short;
    } CASES[] = {{NOON + 5400000.0, "13:30", "13:30"},
                 {NOON + 1.0, "12:01", "12:01"},
                 {NOON + 46800000.0, "tomorrow 01:00", "Thu 01:00"},
                 {NOON + 86400000.0 * 6, "2026-12-29 12:00", "Tue 12:00"},
                 {NOON + 86400000.0 * 7, "2026-12-30 12:00", "2026-12-30"},
                 {NOON + 864000000.0, "2027-01-02 12:00", "2027-01-02"},
                 {NOON + 86400000.0 * 432, "2028-02-28 12:00", "2028-02-28"},
                 {NOON + 86400000.0 * 433, "2028-02-29 12:00", "2028-02-29"},
                 {NOON, NULL, NULL},
                 {-1.0, NULL, NULL},
                 {1e300, NULL, NULL}};
    services_begin();
    for (size_t index = 0; index < sizeof CASES / sizeof *CASES; index++) {
        sheet sheet = {0};
        double until = CASES[index].until;
        expect_time("until", index, pages_until(&sheet, &STAND_IN_CLOCK, until), CASES[index].shown);
        expect_time("in short", index, pages_until_in_short(&sheet, &STAND_IN_CLOCK, until), CASES[index].in_short);
        sheet_free(&sheet);
    }
}

static void what_is_missing_is_refused(void) {
    two_connectors();
    for (int missing = 0; missing < 7; missing++) {
        spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
        forebay_pages_open_argument argument = open_argument(&terminal.writer);
        argument.writer = missing == 0 ? NULL : argument.writer;
        argument.prefix = missing == 1 ? NULL : argument.prefix;
        argument.host_id = missing == 2 ? "" : argument.host_id;
        argument.ui = missing == 3 ? NULL : argument.ui;
        argument.processes = missing == 4 ? NULL : argument.processes;
        argument.places = missing == 5 ? NULL : argument.places;
        argument.size = missing == 6 ? 8 : argument.size;
        support_case_count++;
        if (pages_definition()->open(NULL, &argument, &pages, &terminal.program, &refusal) != SPISOR_MALFORMED ||
            refusal.detail == NULL) {
            support_failf("open", "case %d was not refused with a reason", missing);
        }
        pages_definition()->release_refusal(NULL, &refusal);
    }
    pages_definition()->close(NULL, NULL);
}

int main(void) {
    a_late_connector_is_asked_while_the_page_stands();
    a_limit_says_until_when();
    a_failing_connector_is_said();
    a_connector_is_asked_once_at_a_time();
    many_models_are_searched();
    every_account_has_a_row();
    the_accounts_of_a_service_lead_onwards();
    a_page_of_its_own_says_the_key_and_why_it_is_paused();
    an_account_that_is_gone_leaves_its_page();
    ids_with_slashes_are_told_apart();
    an_entry_that_is_no_account_hides_no_other();
    a_long_list_of_accounts_ends_and_says_so();
    a_pick_says_the_size_and_the_key();
    a_pick_says_beneath_that_a_key_is_missing();
    what_a_connector_has_problems_with_is_said();
    what_is_not_said_leaves_the_pages_as_they_were();
    a_pick_is_told_once();
    an_action_on_an_item();
    leaving_stops_an_action();
    a_key_is_never_shown();
    what_a_field_does_not_show_is_not_sent();
    a_key_is_found_as_plugins_change_it();
    a_key_goes_with_the_run_it_was_for();
    an_action_that_was_too_quick_to_stop();
    what_a_left_action_came_to_is_said();
    a_refusal_after_its_page_was_left_is_said();
    an_answer_that_is_a_text_is_said();
    what_is_said_of_a_left_action_waits_for_a_page();
    what_was_not_drawn_is_said_once_its_page_is_left();
    a_page_opened_first_says_what_is_wrong();
    a_form_says_what_is_empty();
    an_action_asks_one_thing_more();
    plugins_that_are_not_on_lead_to_their_page();
    times_are_the_users();
    what_is_missing_is_refused();
    printf("%d cases, %d failures\n", support_case_count, support_failures);
    return support_failures == 0 ? 0 : 1;
}

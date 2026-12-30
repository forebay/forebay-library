#ifndef FOREBAY_TEST_PAGES_ORCHARD_H
#define FOREBAY_TEST_PAGES_ORCHARD_H

/** @file Two invented connectors: `plum`, which lists its services at once, and `quince`, which has keyed ones to add. */

#include "pages_services.h"
#include "pages_terminal.h"

#define PLUM_MANIFEST                                                                                                     \
    "{\"id\":\"plum\",\"displayName\":\"Plum\",\"capabilities\":{\"provides\":[\"forebay.connector\"]},\"actions\":{"      \
    "\"list\":{\"label\":\"List\",\"answers\":\"items\"},"                                                                 \
    "\"login\":{\"label\":\"Sign in at Plum\",\"inputs\":{\"code\":{\"type\":\"text\",\"label\":\"Code\",\"asked\":true}}}," \
    "\"pause\":{\"label\":\"Pause\",\"note\":\"Nothing is sent to it meanwhile.\",\"item\":\"account\","                    \
    "\"states\":[\"ready\",\"limited\"],\"inputs\":{\"account\":{\"type\":\"text\"}}},"                                    \
    "\"resume\":{\"label\":\"Resume\",\"item\":\"account\",\"states\":[\"paused\"],\"inputs\":{\"account\":{\"type\":\"text\"}}}," \
    "\"remove\":{\"label\":\"Remove the account\",\"item\":\"account\",\"tone\":\"danger\",\"confirm\":\"Remove this account?\"," \
    "\"inputs\":{\"account\":{\"type\":\"text\"}}}}}"

#define PLUM_LISTING                                                                                                \
    "{\"provider\":\"plum-models\",\"items\":["                                                                      \
    "{\"id\":\"ada\",\"label\":\"ada@plum.example\",\"state\":\"limited\",\"until\":1798032600000},"                  \
    "{\"id\":\"ben\",\"label\":\"ben@plum.example\",\"state\":\"ready\",\"said\":\"signed in\"}],"                    \
    "\"models\":[{\"id\":\"stone-1\",\"name\":\"Stone One\",\"item\":\"ada\"},{\"id\":\"stone-2\",\"item\":\"ben\"}]}"

#define QUINCE_MANIFEST                                                                                             \
    "{\"id\":\"quince\",\"displayName\":\"Quince\",\"capabilities\":{\"provides\":[\"forebay.connector\"]},\"actions\":{" \
    "\"services\":{\"label\":\"List\",\"answers\":\"items\"},"                                                       \
    "\"add\":{\"label\":\"Add a service\",\"inputs\":{"                                                              \
    "\"name\":{\"type\":\"text\",\"label\":\"Short name\"},\"address\":{\"type\":\"text\",\"label\":\"Address\"},"      \
    "\"format\":{\"type\":\"choice\",\"label\":\"Format\",\"choices\":[\"round\",\"flat\"]},"                           \
    "\"models\":{\"type\":\"list\",\"label\":\"Models\",\"asked\":true},"                                             \
    "\"service\":{\"type\":\"text\",\"label\":\"Service\",\"asked\":true},"                                          \
    "\"key\":{\"type\":\"secret\",\"label\":\"Key\",\"help\":\"empty for a server that checks none\",\"optional\":true}}," \
    "\"ready\":{\"input\":\"service\",\"entries\":[{\"id\":\"kiln\",\"label\":\"Kiln\",\"said\":\"fast\","              \
    "\"notes\":[\"Kiln keeps what you send for a day.\"],\"link\":{\"label\":\"Make a key\",\"url\":\"https://kiln.example/keys\"}," \
    "\"input\":{\"name\":\"kiln\",\"address\":\"https://kiln.example\",\"format\":\"round\"}}]},"                      \
    "\"setting\":{\"key\":\"services\",\"add\":{\"id\":\"name\",\"address\":\"address\"}}},"                           \
    "\"set-key\":{\"label\":\"Set a new key\",\"item\":\"name\",\"inputs\":{\"name\":{\"type\":\"text\"},"              \
    "\"key\":{\"type\":\"secret\",\"label\":\"Key\"}}}}}"

#define QUINCE_LISTING                                                                                             \
    "{\"items\":[{\"id\":\"mill\",\"label\":\"Mill\",\"state\":\"problem\",\"said\":\"the key was refused\","          \
    "\"fix\":\"set a new key\"}],\"models\":[{\"id\":\"mill/grain\",\"name\":\"Grain\",\"item\":\"mill\"}]}"

/** Not a real key; it is what no page may ever hold. */
#define TYPED_KEY "sk-invented-7f3a"

/** What `quince` lists once it says which keys are there: accounts behind a service, and words and lists that are none. */
#define KEYED_LISTING                                                                                                \
    "{\"items\":[{\"id\":\"mill\",\"label\":\"Mill\",\"state\":\"ready\",\"said\":\"Account 1 answers next.\"," \
    "\"credential\":\"key\",\"accounts\":["                                                                      \
    "{\"id\":\"1\",\"label\":\"Account 1\",\"state\":\"ready\",\"said\":\"key saved\",\"credential\":\"key\"},"  \
    "{\"id\":\"2\",\"label\":\"Account 2 (work)\",\"state\":\"limited\",\"until\":1798032600000,\"credential\":\"key\"}," \
    "{\"id\":\"3\",\"state\":\"problem\",\"said\":\"set one\",\"fix\":\"set its key\",\"credential\":\"missing\"}]}," \
    "{\"id\":\"eve\",\"state\":\"paused\",\"said\":\"by you\",\"credential\":\"login\",\"accounts\":[]},"      \
    "{\"id\":\"shed\",\"state\":\"ready\",\"credential\":\"none\",\"accounts\":{\"id\":\"no list\"}},"             \
    "{\"id\":\"odd\",\"state\":\"paused\",\"credential\":\"" TYPED_KEY "\",\"accounts\":[\"" TYPED_KEY "\"]}],"       \
    "\"problems\":[\"a kept key could not be read\"],"                                                             \
    "\"models\":[{\"id\":\"grain\",\"item\":\"mill\",\"context\":128000},{\"id\":\"husk\",\"item\":\"eve\"}]}"

#define HEDGE_MANIFEST "{\"id\":\"hedge\",\"displayName\":\"Hedge\",\"capabilities\":{\"provides\":[\"fence\"]}}"

#define OFFERED                                                                                                    \
    "[{\"id\":\"pear\",\"version\":\"1.0.0\",\"displayName\":\"Pear\",\"provides\":[\"forebay.connector\"],"          \
    "\"ready\":[{\"action\":\"add\",\"id\":\"oven\",\"label\":\"Oven\"}]},{\"id\":\"moss\",\"version\":\"1.0.0\"}]"

static stand_in_terminal terminal;
static forebay_pages_handle *pages;

static inline void two_connectors(void) {
    services_begin();
    terminal_begin(&terminal);
    services.manifests[0] = HEDGE_MANIFEST;
    services.manifests[1] = PLUM_MANIFEST;
    services.manifests[2] = QUINCE_MANIFEST;
    services.available = OFFERED;
    services.answers[0] = (stand_in_answer){"plum", "list", PLUM_LISTING, NULL};
    services.answers[1] = (stand_in_answer){"quince", "services", QUINCE_LISTING, NULL};
}

static inline spisor_status open_pages_here(void) {
    const forebay_pages_open_argument argument = open_argument(&terminal.writer);
    return pages_open_with(&STAND_IN_CLOCK, &STAND_IN_THREADS, &argument, &pages, &terminal.program, NULL);
}

static inline void close_pages_here(void) {
    while (terminal.depth > 0) {
        leave_top(&terminal);
    }
    pages_definition()->close(NULL, pages);
    pages = NULL;
}

#endif

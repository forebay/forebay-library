#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <weivel/contracts.h>
#include <weivel/library.h>

#include "check.h"
#include "declaration_file.h"
#include "service_names.h"
#include "definition_symbols.h"

/**
 * @file
 * Reads `library.json` with the weivel standard's own reader and requires it to declare forebay-library 0.7.0 with no
 * release, since every service is a definition, and reads the text the build wrote of its contracts, which it also holds
 * to the library. The text names exactly the `forebay_*_definition_of` a header under `include/forebay` declares,
 * each for the service whose word is the symbol's middle. A header including `definition.h` with no getter declares a
 * contract for plugins instead, `forebay_<word>_definition`, which the text holds as `forebay.<word>`. The symbols come
 * from the headers at configure time, so a service or a contract added to a header and left out of the text fails here,
 * and so does a header with no getter that declares no contract.
 */

static const char *const header_symbols[] = {FOREBAY_DEFINITION_SYMBOLS};
static const size_t header_symbol_count = sizeof header_symbols / sizeof header_symbols[0];
static const char *const contract_definitions[] = {FOREBAY_CONTRACT_DEFINITIONS NULL};
static const size_t contract_definition_count = sizeof contract_definitions / sizeof contract_definitions[0] - 1;

static const char definition_prefix[] = "forebay_";
static const char definition_suffix[] = "_definition_of";
static const char contract_suffix[] = "_definition";

static int read_library(weivel_standard_library *library) {
    size_t length = 0;
    char *text = read_test_file(FOREBAY_DECLARATION_PATH, &length);
    weivel_standard_refusal refusal = WEIVEL_INIT(weivel_standard_refusal);
    weivel_status status;
    CHECK(text != NULL);
    if (text == NULL) {
        fprintf(stderr, "could not read %s\n", FOREBAY_DECLARATION_PATH);
        return 0;
    }
    status = weivel_standard_read_library(text, length, library, &refusal);
    free(text);
    if (status != WEIVEL_STATUS_OK) {
        fprintf(stderr, "the declaration was refused at \"%s\": %s\n", refusal.path == NULL ? "" : refusal.path,
                refusal.detail == NULL ? "" : refusal.detail);
        weivel_standard_refusal_release(&refusal);
        check_failures++;
        return 0;
    }
    return 1;
}

static int is_name_of(const char *name, const char *id, const char *suffix) {
    char expected[192];
    snprintf(expected, sizeof expected, "%s%s%s", definition_prefix, service_word(id), suffix);
    return strcmp(name, expected) == 0;
}

static int is_named(const char *const *names, size_t count, const char *id, const char *suffix) {
    for (size_t index = 0; index < count; index++) {
        if (is_name_of(names[index], id, suffix)) {
            return 1;
        }
    }
    return 0;
}

/** Whether a header declares the contract: a getter for one the library answers, a definition without one for plugins'. */
static int is_in_a_header(const weivel_standard_contract *contract) {
    if (contract->table == WEIVEL_STANDARD_CONTRACT_ANSWERED) {
        return is_name_of(contract->answered_by, contract->id, definition_suffix) &&
               is_named(header_symbols, header_symbol_count, contract->id, definition_suffix);
    }
    return contract->table == WEIVEL_STANDARD_CONTRACT_PROVIDED_BY_PLUGINS &&
           is_named(contract_definitions, contract_definition_count, contract->id, contract_suffix);
}

static void the_text_holds_every_header_definition_and_nothing_else(void) {
    size_t length = 0;
    char *text = read_test_file(FOREBAY_TEXT_PATH, &length);
    weivel_standard_contracts *read = NULL;
    size_t count = 0;
    CHECK(text != NULL && weivel_standard_read_contracts(text, length, &read, NULL) == WEIVEL_STATUS_OK);
    free(text);
    const weivel_standard_contract *contracts = weivel_standard_contracts_all(read, &count);
    for (size_t index = 0; index < count; index++) {
        if (!is_in_a_header(&contracts[index])) {
            fprintf(stderr, "no header under include/forebay declares %s\n", contracts[index].id);
            check_failures++;
        }
    }
    CHECK(header_symbol_count + contract_definition_count == FOREBAY_DEFINITION_HEADER_COUNT);
    CHECK(count == header_symbol_count + contract_definition_count);
    weivel_standard_contracts_release(read);
}

static void the_declaration_reads_in_the_standards_format(void) {
    weivel_standard_library library = WEIVEL_INIT(weivel_standard_library);
    if (!read_library(&library)) {
        return;
    }
    check_text(library.import_name, "forebay-library", "importName");
    check_text(library.version, "0.7.0", "version");
    CHECK(library.release == NULL);
    weivel_standard_library_release(&library);
}

int main(void) {
    the_declaration_reads_in_the_standards_format();
    the_text_holds_every_header_definition_and_nothing_else();
    return check_summary("declaration_test");
}

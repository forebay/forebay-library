# A comparison made once and never landed: the text weivel-describe writes of every contract forebay's library has, held
# against the descriptions the built library answers.
include(contract_text.cmake)

file(GLOB forebay_headers ${PROJECT_SOURCE_DIR}/include/forebay/*.h)
list(SORT forebay_headers)
set(headers ${spisor_library_SOURCE_DIR}/include/spisor/status.h ${forebay_headers})
set(CONTRACT_TEXTS "")
contract_text(routing forebay.flow.0 forebay_routing_definition ANSWERED_BY forebay_routing_definition_of
    HEADERS ${headers})
contract_text(accounts forebay.accounts forebay_accounts_definition ANSWERED_BY forebay_accounts_definition_of
    HEADERS ${headers})
foreach(service anthropic openai responses gemini)
    contract_text(${service} ${service} forebay_${service}_definition ANSWERED_BY forebay_${service}_definition_of
        HEADERS ${headers})
endforeach()
contract_text(connector forebay.connector forebay_connector_definition PLUGINS HEADERS ${headers})

set(COMPARE_SOURCES unexported.c)
contract_text_comparison(forebay_library ${PROJECT_SOURCE_DIR}/library.json)
spisor_bound_tests()

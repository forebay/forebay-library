spisor_bound_tests()

set(forebay_spisor_test_directory ${spisor_library_SOURCE_DIR}/test)

function(forebay_vector_list service)
    file(GLOB vectors CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vectors/${service}/*.json)
    list(SORT vectors)
    string(REPLACE ";" "\n" vector_lines "${vectors}")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/${service}_vectors.txt "${vector_lines}\n")
endfunction()

# A test calling the definitions through the library's objects, so it can choose the allocator it counts with.
function(forebay_definition_test name allocator)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE forebay_objects ${allocator} spisor_vector_reader)
    target_include_directories(${name} PRIVATE ${spisor_library_SOURCE_DIR}/src ${forebay_spisor_test_directory})
    target_compile_definitions(${name} PRIVATE LIBRARY_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}" ${ARGN})
    spisor_strict_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_executable(routing_pattern_test routing_pattern_test.c ${PROJECT_SOURCE_DIR}/src/routing_pattern.c)
target_include_directories(routing_pattern_test PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(routing_pattern_test PRIVATE spisor_library spisor_allocator)
spisor_strict_warnings(routing_pattern_test)
add_test(NAME routing_pattern_test COMMAND routing_pattern_test)

add_executable(index_map_test index_map_test.c ${PROJECT_SOURCE_DIR}/src/index_map.c)
target_include_directories(index_map_test PRIVATE ${PROJECT_SOURCE_DIR}/src ${forebay_spisor_test_directory})
target_link_libraries(index_map_test PRIVATE spisor_library spisor_allocator)
target_compile_definitions(index_map_test PRIVATE LIBRARY_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}")
spisor_strict_warnings(index_map_test)
add_test(NAME index_map_test COMMAND index_map_test)

foreach(name IN ITEMS model_map_test model_map_shape_test)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE forebay_model_map spisor_library spisor_allocator)
    target_include_directories(${name} PRIVATE ${forebay_spisor_test_directory})
    target_compile_definitions(${name} PRIVATE
        FOREBAY_MODEL_MAP_VECTORS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/vectors/model-map.json")
    spisor_strict_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endforeach()

forebay_vector_list(routing)
set(forebay_routing_vectors ROUTING_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/routing_vectors.txt")
forebay_definition_test(routing_test spisor_allocator ${forebay_routing_vectors})
forebay_definition_test(routing_out_of_memory_test spisor_allocator_counting ${forebay_routing_vectors})
forebay_definition_test(routing_held_test spisor_allocator)
forebay_definition_test(routing_servers_test spisor_allocator_counting)
forebay_definition_test(routing_servers_released_test spisor_allocator)
forebay_definition_test(routing_servers_unread_test spisor_allocator)
forebay_definition_test(told_line_test spisor_allocator)
forebay_definition_test(routing_own_login_test spisor_allocator)
forebay_definition_test(anthropic_shared_test spisor_allocator_counting)
forebay_definition_test(routing_step_test spisor_allocator)
forebay_definition_test(routing_notices_test spisor_allocator)
forebay_definition_test(routing_notices_concurrent_test spisor_allocator)

foreach(pages_case IN ITEMS pages_test pages_late_test pages_offers_test pages_threads_test pages_untold_test)
    forebay_definition_test(${pages_case} spisor_allocator)
    target_include_directories(${pages_case} PRIVATE ${PROJECT_SOURCE_DIR}/src)
endforeach()
forebay_definition_test(pages_out_of_memory_test spisor_allocator_counting)
target_include_directories(pages_out_of_memory_test PRIVATE ${PROJECT_SOURCE_DIR}/src)

add_test(NAME sources_are_ascii
    COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${PROJECT_SOURCE_DIR}/src
        -P ${forebay_spisor_test_directory}/ascii_check.cmake)
add_test(NAME public_headers_are_ascii
    COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${PROJECT_SOURCE_DIR}/include
        -P ${forebay_spisor_test_directory}/ascii_check.cmake)
add_test(NAME install_pins_test
    COMMAND ${CMAKE_COMMAND} -DREPO=${PROJECT_SOURCE_DIR} -P ${spisor_library_SOURCE_DIR}/cmake/check_install_pins.cmake)

include(${spisor_library_SOURCE_DIR}/cmake/header_isolation.cmake)
file(GLOB forebay_isolated_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/include/forebay/*.h)
spisor_refuse_name_in_headers(public_headers_without_cjson NAME cJSON HEADERS ${forebay_isolated_headers}
    INCLUDE_DIRECTORIES ${PROJECT_SOURCE_DIR}/include ${spisor_library_SOURCE_DIR}/include)

forebay_vector_list(accounts)
set(forebay_accounts_vectors ACCOUNTS_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/accounts_vectors.txt")
forebay_definition_test(accounts_test spisor_allocator ${forebay_accounts_vectors})
forebay_definition_test(accounts_out_of_memory_test spisor_allocator_counting ${forebay_accounts_vectors})

# IR JSON to forebay/ir.h's structs and back, for tests that build IR inputs and compare IR outputs.
add_library(forebay_ir_json STATIC EXCLUDE_FROM_ALL
    ir_json_arena.c
    ir_json_names.c
    ir_json_read.c
    ir_json_read_blocks.c
    ir_json_read_events.c
    ir_json_read_members.c
    ir_json_schema_form.c
    ir_json_write.c
    ir_json_write_blocks.c
    ir_json_write_events.c
    ir_json_write_members.c)
target_include_directories(forebay_ir_json PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(forebay_ir_json PUBLIC spisor_library)
set_target_properties(forebay_ir_json PROPERTIES SPISOR_TEST_ONLY TRUE)
spisor_strict_warnings(forebay_ir_json)

forebay_vector_list(ir)
forebay_vector_list(anthropic)
forebay_definition_test(ir_codec_test spisor_allocator
    IR_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/ir_vectors.txt"
    ANTHROPIC_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/anthropic_vectors.txt")
target_link_libraries(ir_codec_test PRIVATE forebay_ir_json)
forebay_definition_test(ir_codec_out_of_memory_test spisor_allocator_counting
    IR_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/ir_vectors.txt"
    ANTHROPIC_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/anthropic_vectors.txt")
target_link_libraries(ir_codec_out_of_memory_test PRIVATE forebay_ir_json)

set(forebay_anthropic_vectors ANTHROPIC_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/anthropic_vectors.txt")
forebay_definition_test(anthropic_test spisor_allocator ${forebay_anthropic_vectors})
forebay_definition_test(anthropic_out_of_memory_test spisor_allocator_counting ${forebay_anthropic_vectors})
forebay_definition_test(anthropic_stream_test spisor_allocator ${forebay_anthropic_vectors})
target_link_libraries(anthropic_test PRIVATE forebay_ir_json)
target_link_libraries(anthropic_stream_test PRIVATE forebay_ir_json)
target_link_libraries(anthropic_out_of_memory_test PRIVATE forebay_ir_json)

forebay_vector_list(openai)
set(forebay_openai_vectors OPENAI_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/openai_vectors.txt")
forebay_definition_test(openai_test spisor_allocator ${forebay_openai_vectors})
forebay_definition_test(openai_out_of_memory_test spisor_allocator_counting ${forebay_openai_vectors})
target_link_libraries(openai_test PRIVATE forebay_ir_json)
target_link_libraries(openai_out_of_memory_test PRIVATE forebay_ir_json)

forebay_vector_list(responses)
set(forebay_responses_vectors RESPONSES_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/responses_vectors.txt")
forebay_definition_test(responses_test spisor_allocator ${forebay_responses_vectors})
forebay_definition_test(responses_out_of_memory_test spisor_allocator_counting ${forebay_responses_vectors})
target_link_libraries(responses_test PRIVATE forebay_ir_json)
target_link_libraries(responses_out_of_memory_test PRIVATE forebay_ir_json)

forebay_definition_test(responses_thinking_test spisor_allocator)

forebay_vector_list(gemini)
set(forebay_gemini_vectors GEMINI_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/gemini_vectors.txt")
forebay_definition_test(gemini_test spisor_allocator ${forebay_gemini_vectors})
forebay_definition_test(gemini_out_of_memory_test spisor_allocator_counting ${forebay_gemini_vectors})
target_link_libraries(gemini_test PRIVATE forebay_ir_json)
target_link_libraries(gemini_out_of_memory_test PRIVATE forebay_ir_json)

forebay_definition_test(left_out_test spisor_allocator)
target_link_libraries(left_out_test PRIVATE forebay_ir_json)

forebay_definition_test(ir_schema_test spisor_allocator IR_VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/ir_vectors.txt"
    IR_SCHEMA_PATH="${PROJECT_SOURCE_DIR}/contracts/ir.schema.json")

forebay_definition_test(cross_format_test spisor_allocator ${forebay_anthropic_vectors} ${forebay_openai_vectors}
    ${forebay_gemini_vectors})

add_executable(accounts_concurrent_test accounts_concurrent_test.c)
target_link_libraries(accounts_concurrent_test PRIVATE forebay_library spisor_library naula spisor_allocator)
target_include_directories(accounts_concurrent_test PRIVATE ${PROJECT_SOURCE_DIR}/include)
spisor_strict_warnings(accounts_concurrent_test)
target_compile_definitions(accounts_concurrent_test PRIVATE LIBRARY_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME accounts_concurrent_test COMMAND accounts_concurrent_test)

add_executable(layouts layouts.c)
target_include_directories(layouts PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(layouts PRIVATE spisor_library)
spisor_strict_warnings(layouts)
add_test(NAME layouts_list_every_public_struct_and_field
    COMMAND ${CMAKE_COMMAND} -DLAYOUTS=$<TARGET_FILE:layouts> -DHEADERS=${PROJECT_SOURCE_DIR}/include
        "-DPREFIX=^forebay_" -P ${spisor_library_SOURCE_DIR}/cmake/layouts_check.cmake)

# A header including definition.h declares a definition: with a getter the library implements it, and without one it
# is a contract the library only describes, for plugins to implement.
file(GLOB forebay_public_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/include/forebay/*.h)
set(forebay_definition_symbols "")
set(forebay_contract_definitions "")
set(forebay_definition_header_count 0)
foreach(header IN LISTS forebay_public_headers)
    file(READ ${header} header_text)
    if(NOT header_text MATCHES "#include \"forebay/definition.h\"")
        continue()
    endif()
    math(EXPR forebay_definition_header_count "${forebay_definition_header_count} + 1")
    string(REGEX MATCHALL "forebay_[a-z_]+_definition_of[ \t\r\n]*[(][ \t\r\n]*void[ \t\r\n]*[)]"
        declarations "${header_text}")
    foreach(declaration IN LISTS declarations)
        string(REGEX MATCH "forebay_[a-z_]+_definition_of" symbol "${declaration}")
        list(APPEND forebay_definition_symbols ${symbol})
    endforeach()
    if(NOT declarations)
        string(REGEX MATCHALL "}[ \t\r\n]*forebay_[a-z_]+_definition;" contracts "${header_text}")
        foreach(contract IN LISTS contracts)
            string(REGEX MATCH "forebay_[a-z_]+_definition" definition "${contract}")
            list(APPEND forebay_contract_definitions ${definition})
        endforeach()
    endif()
endforeach()
list(REMOVE_DUPLICATES forebay_definition_symbols)
string(JOIN [[", "]] forebay_definition_symbol_list ${forebay_definition_symbols})
set(forebay_contract_definition_list "")
foreach(definition IN LISTS forebay_contract_definitions)
    string(APPEND forebay_contract_definition_list "\"${definition}\", ")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/definition_symbols.h
    CONTENT [[#define FOREBAY_DEFINITION_SYMBOLS "@forebay_definition_symbol_list@"
#define FOREBAY_CONTRACT_DEFINITIONS @forebay_contract_definition_list@
#define FOREBAY_DEFINITION_HEADER_COUNT @forebay_definition_header_count@
]])

add_executable(declaration_test declaration_test.c)
target_include_directories(declaration_test PRIVATE ${forebay_spisor_test_directory}
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(declaration_test PRIVATE FOREBAY_DECLARATION_PATH="${PROJECT_SOURCE_DIR}/library.json"
    FOREBAY_TEXT_PATH="$<TARGET_PROPERTY:forebay_library,WEIVEL_CONTRACTS_TEXT>")
add_dependencies(declaration_test forebay_library)
target_link_libraries(declaration_test PRIVATE weivel_standard)
spisor_strict_warnings(declaration_test)
add_test(NAME declaration_test COMMAND declaration_test)

set(forebay_pages_options --contract forebay.pages.0 --definition forebay_pages_definition
    --answered-by forebay_pages_definition_of --status spisor_status --refusal spisor_refusal
    --value spisor_value --tree spisor_value_tree)
foreach(text IN LISTS forebay_pages_nested_texts)
    list(APPEND forebay_pages_options --text-of ${text})
endforeach()
add_test(NAME pages_text_is_what_its_header_says
    COMMAND ${CMAKE_COMMAND} -DDESCRIBE=$<TARGET_FILE:weivel-describe>
        -DTEXT=${PROJECT_SOURCE_DIR}/include/forebay/pages.contracts
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/pages.contracts
        "-DHEADERS=${forebay_pages_headers}" "-DOPTIONS=${forebay_pages_options}"
        -P ${spisor_library_SOURCE_DIR}/cmake/contract_text_check.cmake)

add_executable(weivel_host_load_test weivel_host_load_test.c)
target_include_directories(weivel_host_load_test PRIVATE ${forebay_spisor_test_directory}
    ${PROJECT_SOURCE_DIR}/include ${spisor_library_SOURCE_DIR}/include)
target_compile_definitions(weivel_host_load_test PRIVATE
    FOREBAY_DECLARATION_PATH="${PROJECT_SOURCE_DIR}/library.json"
    FOREBAY_LIBRARY_PATH="$<TARGET_FILE:forebay_library>" WEIVEL_CORE_PATH="$<TARGET_FILE:weivel_core_shared>")
target_link_libraries(weivel_host_load_test PRIVATE weivel_c_standard)
add_dependencies(weivel_host_load_test forebay_library weivel_core_shared)
spisor_strict_warnings(weivel_host_load_test)
add_test(NAME weivel_host_load_test COMMAND weivel_host_load_test)

spisor_add_described_checks(LIBRARY forebay_library DECLARATION ${PROJECT_SOURCE_DIR}/library.json)

if(MSVC)
    set(forebay_export_lister ${CMAKE_LINKER})
    set(forebay_export_format pe)
elseif(APPLE)
    set(forebay_export_lister ${CMAKE_NM})
    set(forebay_export_format macho)
else()
    set(forebay_export_lister ${CMAKE_NM})
    set(forebay_export_format elf)
endif()
string(JOIN "," forebay_expected_exports ${forebay_definition_symbols} forebay_contracts)
add_test(NAME forebay_exports_only_definitions_test
    COMMAND ${CMAKE_COMMAND} -DLIBRARY=$<TARGET_FILE:forebay_library> -DLISTER=${forebay_export_lister}
        -DFORMAT=${forebay_export_format} -DEXPECTED=${forebay_expected_exports}
        -P ${spisor_library_SOURCE_DIR}/cmake/exports_check.cmake)

add_subdirectory(bindings)

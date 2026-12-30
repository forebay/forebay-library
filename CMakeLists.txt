cmake_minimum_required(VERSION 3.19)
project(forebay_library C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(forebay_siblings ${CMAKE_CURRENT_SOURCE_DIR}/siblings)
if(NOT EXISTS ${forebay_siblings}/library/CMakeLists.txt)
    message(FATAL_ERROR "siblings/library is missing: check out the dependency repo.json declares")
endif()

include(${forebay_siblings}/library/cmake/sanitizers.cmake)
add_subdirectory(${forebay_siblings}/library ${PROJECT_BINARY_DIR}/siblings/library)
include(${forebay_siblings}/library/cmake/allocation_check.cmake)
include(${forebay_siblings}/library/cmake/link_graph.cmake)
spisor_refuse_plain_allocation(${CMAKE_CURRENT_SOURCE_DIR}/src)

foreach(output RUNTIME LIBRARY ARCHIVE)
    set(CMAKE_${output}_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_${output}_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
endforeach()

# The user's model map read as JSON, for the library's routing and for a loader's program that links it.
add_library(forebay_model_map STATIC model_map/model_map.c)
target_include_directories(forebay_model_map PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(forebay_model_map PUBLIC naula)
set_target_properties(forebay_model_map PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
spisor_strict_warnings(forebay_model_map)

add_library(forebay_objects OBJECT
    src/accounts_availability.c
    src/accounts_backoff.c
    src/accounts_definition.c
    src/accounts_manage.c
    src/accounts_quota.c
    src/accounts_report.c
    src/accounts_secrets.c
    src/accounts_select.c
    src/accounts_store.c
    src/accounts_support.c
    src/accounts_token.c
    src/answer_storage.c
    src/anthropic_body.c
    src/anthropic_cut.c
    src/anthropic_decode_blocks.c
    src/anthropic_decode_request.c
    src/anthropic_decode_response.c
    src/anthropic_decode_stream.c
    src/anthropic_definition.c
    src/anthropic_encode_blocks.c
    src/anthropic_encode_request.c
    src/anthropic_encode_response.c
    src/anthropic_encode_stream.c
    src/anthropic_estimate.c
    src/anthropic_forwarded_headers.c
    src/anthropic_marks.c
    src/anthropic_prompt_models.c
    src/anthropic_rate_limit_reply.c
    src/anthropic_reply_head.c
    src/anthropic_request_answer.c
    src/anthropic_reset_time.c
    src/anthropic_route.c
    src/anthropic_stop_reason.c
    src/anthropic_stream_decoder.c
    src/anthropic_stream_encoder.c
    src/unsigned_thinking.c
    src/anthropic_usage.c
    src/anthropic_wire_shapes.c
    src/body_read.c
    src/byte_buffer.c
    src/data_url.c
    src/definition_support.c
    src/event_feed.c
    src/gemini_decode_parts.c
    src/gemini_decode_request.c
    src/gemini_decode_response.c
    src/gemini_decode_stream.c
    src/gemini_definition.c
    src/gemini_encode_parts.c
    src/gemini_encode_request.c
    src/gemini_encode_response.c
    src/gemini_encode_stream.c
    src/gemini_id_plan.c
    src/gemini_snake_case.c
    src/gemini_stream_decoder.c
    src/gemini_stream_encoder.c
    src/gemini_tables.c
    src/index_map.c
    src/ir_check.c
    src/ir_request.c
    src/json_scan.c
    src/left_out.c
    src/openai_decode_parts.c
    src/openai_decode_request.c
    src/openai_decode_response.c
    src/openai_decode_stream.c
    src/openai_definition.c
    src/openai_encode_parts.c
    src/openai_encode_request.c
    src/openai_encode_response.c
    src/openai_encode_stream.c
    src/openai_stream_decoder.c
    src/openai_stream_encoder.c
    src/openai_tables.c
    src/pages/account.c
    src/pages/accounts.c
    src/pages/action.c
    src/pages/add.c
    src/pages/clock.c
    src/pages/declared.c
    src/pages/flow.c
    src/pages/flow_given.c
    src/pages/id_set.c
    src/pages/item_actions.c
    src/pages/job.c
    src/pages/jobs.c
    src/pages/offering.c
    src/pages/offers.c
    src/pages/open.c
    src/pages/page.c
    src/pages/pick_model.c
    src/pages/provider.c
    src/pages/providers.c
    src/pages/reading.c
    src/pages/sheet.c
    src/pages/standing.c
    src/pages/state.c
    src/pages/teller.c
    src/pages/thread.c
    src/pages/untold.c
    src/pages/untold_file.c
    src/pages/untold_news.c
    src/pages/untold_run.c
    src/responses_decode_response.c
    src/responses_decode_stream.c
    src/responses_definition.c
    src/responses_encode_input.c
    src/responses_encode_request.c
    src/responses_note.c
    src/responses_sealed.c
    src/responses_stream_decoder.c
    src/responses_tables.c
    src/routing_answers.c
    src/routing_arguments.c
    src/routing_arrival.c
    src/routing_catalog.c
    src/routing_catalog_answer.c
    src/routing_catalog_decide.c
    src/routing_catalog_kept.c
    src/routing_definition.c
    src/routing_definition_step.c
    src/routing_failure.c
    src/routing_headers.c
    src/routing_limits.c
    src/model_id.c
    src/routing_full_id.c
    src/routing_model_entries.c
    src/routing_served_entries.c
    src/routing_model_map.c
    src/routing_model_takes.c
    src/routing_notices.c
    src/routing_outcome.c
    src/routing_pattern.c
    src/routing_resolve.c
    src/routing_own_service.c
    src/routing_plan.c
    src/routing_session.c
    src/routing_step.c
    src/routing_step_answer.c
    src/routing_step_output.c
    src/routing_next_account.c
    src/routing_step_walk.c
    src/routing_support.c
    src/routing_tiers.c
    src/routing_unsure.c
    src/routing_held.c
    src/routing_server_record.c
    src/routing_servers.c
    src/store_document.c
    src/store_file.c
    src/routing_upstream.c
    src/routing_vendor_reason.c
    src/service_support.c
    src/sse_frames.c
    src/stop_reason_map.c
    src/told_line.c
    src/usage_map.c
    src/wire_body.c
    src/wire_read.c
    src/wire_reader.c
    src/wire_refusal.c
    src/wire_writer.c)
target_include_directories(forebay_objects PUBLIC include PRIVATE src)
target_link_libraries(forebay_objects PUBLIC spisor_library naula forebay_model_map)
target_compile_definitions(forebay_objects PRIVATE FOREBAY_LIBRARY_BUILDING)
set_target_properties(forebay_objects PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
spisor_strict_warnings(forebay_objects)

add_library(forebay_library SHARED src/library_load.c)
target_link_libraries(forebay_library PRIVATE forebay_objects spisor_allocator)
target_compile_definitions(forebay_library PRIVATE FOREBAY_LIBRARY_BUILDING)
set_target_properties(forebay_library PROPERTIES C_VISIBILITY_PRESET hidden)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(forebay_library PRIVATE -Wl,--exclude-libs,ALL)
endif()
spisor_strict_warnings(forebay_library)

file(GLOB forebay_described_headers CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/forebay/*.h)
list(SORT forebay_described_headers)
# The pages nest contracts of other libraries, which no other service's description knows.
list(FILTER forebay_described_headers EXCLUDE REGEX "/pages[.]h$")

# forebay_contract(<id> <the word its C names carry> <weivel_contract's origin of the table>...)
function(forebay_contract id word)
    weivel_contract(forebay_library ${id} DEFINITION forebay_${word}_definition ${ARGN}
        HEADERS ${spisor_library_SOURCE_DIR}/include/spisor/status.h ${forebay_described_headers}
        STATUS spisor_status REFUSAL spisor_refusal VALUE spisor_value TREE spisor_value_tree)
endfunction()
forebay_contract(forebay.flow.0 routing ANSWERED_BY forebay_routing_definition_of)
forebay_contract(forebay.accounts accounts ANSWERED_BY forebay_accounts_definition_of)
foreach(format IN ITEMS anthropic openai responses gemini)
    forebay_contract(${format} ${format} ANSWERED_BY forebay_${format}_definition_of)
endforeach()
forebay_contract(forebay.connector connector PROVIDED_BY_PLUGINS)
set(forebay_spisor_headers ${spisor_library_SOURCE_DIR}/include)
set(forebay_pages_headers ${forebay_spisor_headers}/spisor/status.h
    ${forebay_spisor_headers}/runtime/environment.h ${forebay_spisor_headers}/terminal/pages.h
    ${CMAKE_CURRENT_SOURCE_DIR}/include/forebay/pages.h)
set(forebay_pages_nested_texts ${spisor_library_SOURCE_DIR}/runtime/recorded.contracts
    ${forebay_spisor_headers}/terminal/pages.contracts)
weivel_contract(forebay_library forebay.pages.0 DEFINITION forebay_pages_definition
    ANSWERED_BY forebay_pages_definition_of
    HEADERS ${forebay_pages_headers}
    TEXT_OF ${forebay_pages_nested_texts}
    STATUS spisor_status REFUSAL spisor_refusal VALUE spisor_value TREE spisor_value_tree)
weivel_carry_contracts(forebay_library FUNCTION forebay_contracts
    EXPORT FOREBAY_DEFINITION_API INCLUDE include/forebay/definition.h)
target_link_libraries(forebay_library PRIVATE weivel_standard)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    enable_testing()
    include(${forebay_siblings}/library/cmake/test_timeouts.cmake)
    spisor_refuse_unbounded_tests("${CMAKE_CURRENT_SOURCE_DIR}")
    spisor_bound_tests()
    spisor_add_weivel()
    weivel_check_contracts(forebay_library DECLARATION library.json)
    weivel_test_offsets(forebay_library)
    add_subdirectory(test)
endif()

spisor_refuse_test_only_links("${CMAKE_CURRENT_SOURCE_DIR}")

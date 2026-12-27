# forebay-library bound from its text by weivel's TypeScript binding. Test-only: nothing here is
# linked into, copied beside or installed with a shipped artifact, and the weivel checkouts are read, never written:
# each is built into this directory. A test whose toolchain or checkout is missing is registered as skipped, saying
# what is missing, never as a pass.

spisor_bound_tests()

set(SPISOR_WEIVEL_TYPESCRIPT_DIR "${CMAKE_SOURCE_DIR}/siblings/typescript" CACHE PATH
    "weivel/typescript at the commit repo.json pins")

# Registers `name` as skipped for `reason`, which ctest prints.
function(forebay_skipped_binding name reason)
    add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} -E echo "SKIPPED: ${reason}")
    set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
endfunction()

set(bindings_unavailable "")
if(SPISOR_SANITIZE)
    set(bindings_unavailable "a sanitized forebay_library cannot be loaded into an unsanitized node")
elseif(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(bindings_unavailable "the tests lay weivel/description.h out for a 64-bit platform only")
endif()

set(typescript_unavailable "${bindings_unavailable}")
find_program(SPISOR_BINDINGS_NODE node)
find_program(SPISOR_BINDINGS_NPM NAMES npm.cmd npm)
if(typescript_unavailable STREQUAL "" AND NOT EXISTS ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package.json)
    string(CONCAT typescript_unavailable "no weivel/typescript checkout at ${SPISOR_WEIVEL_TYPESCRIPT_DIR}: "
        "check it out at the commit repo.json pins, or set SPISOR_WEIVEL_TYPESCRIPT_DIR")
elseif(typescript_unavailable STREQUAL "" AND (NOT SPISOR_BINDINGS_NODE OR NOT SPISOR_BINDINGS_NPM))
    set(typescript_unavailable "node and npm were not found on the PATH")
endif()
if(typescript_unavailable STREQUAL "")
    file(READ ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package.json typescript_package)
    string(JSON node_engine GET "${typescript_package}" engines node)
    string(REGEX REPLACE "^>=" "" node_needed "${node_engine}")
    execute_process(COMMAND ${SPISOR_BINDINGS_NODE} --version OUTPUT_VARIABLE node_version
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REGEX REPLACE "^v" "" node_version "${node_version}")
    if(node_version VERSION_LESS node_needed)
        set(typescript_unavailable "node ${node_version} is older than the ${node_needed} weivel/typescript needs")
    endif()
endif()

if(NOT typescript_unavailable STREQUAL "")
    foreach(name bindings_typescript bindings_typescript_cost)
        forebay_skipped_binding(${name} "${typescript_unavailable}")
    endforeach()
endif()

if(NOT typescript_unavailable STREQUAL "")
    return()
endif()

# The standard's test library, which it defines itself only as a top-level project.
add_subdirectory(${CMAKE_SOURCE_DIR}/siblings/standard/test/echo ${CMAKE_CURRENT_BINARY_DIR}/echo EXCLUDE_FROM_ALL)
set_target_properties(weivel_standard_echo PROPERTIES SPISOR_TEST_ONLY TRUE)

add_custom_target(forebay_bindings_natives ALL)
add_dependencies(forebay_bindings_natives forebay_library weivel_core_shared weivel_standard_shared
    weivel_standard_echo)

set(bindings_paths SPISOR_BINDINGS_LIBRARY=$<TARGET_FILE:forebay_library>
    SPISOR_BINDINGS_DECLARATION=${PROJECT_SOURCE_DIR}/library.json
    SPISOR_BINDINGS_CORE=$<TARGET_FILE:weivel_core_shared>
    SPISOR_BINDINGS_STANDARD=$<TARGET_FILE:weivel_standard_shared>
    SPISOR_BINDINGS_ECHO=$<TARGET_FILE:weivel_standard_echo>)

# Registers the test `name` running COMMAND with ENVIRONMENT beside the paths of the built natives.
function(forebay_binding_test name)
    cmake_parse_arguments(binding "" "" "COMMAND;ENVIRONMENT" ${ARGN})
    add_test(NAME ${name} COMMAND ${binding_COMMAND})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${bindings_paths};${binding_ENVIRONMENT}")
endfunction()

if(typescript_unavailable STREQUAL "")
    set(package ${CMAKE_CURRENT_BINARY_DIR}/weivel-typescript)
    file(MAKE_DIRECTORY ${package})
    file(GLOB_RECURSE typescript_sources CONFIGURE_DEPENDS ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/src/*.ts)
    add_custom_command(OUTPUT ${package}/installed.stamp
        COMMAND ${CMAKE_COMMAND} -E copy ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package.json
            ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package-lock.json ${package}
        COMMAND ${SPISOR_BINDINGS_NPM} ci --no-audit --no-fund
        COMMAND ${CMAKE_COMMAND} -E touch ${package}/installed.stamp
        DEPENDS ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package.json ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/package-lock.json
        WORKING_DIRECTORY ${package}
        COMMENT "Installing weivel/typescript's dependencies into the build tree"
        VERBATIM)
    add_custom_command(OUTPUT ${package}/compiled.stamp
        COMMAND ${CMAKE_COMMAND} -E rm -rf ${package}/src ${package}/dist
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/src ${package}/src
        COMMAND ${CMAKE_COMMAND} -E copy ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/tsconfig.json ${package}
        COMMAND ${SPISOR_BINDINGS_NODE} ${package}/node_modules/typescript/bin/tsc -p ${package}/tsconfig.json
        COMMAND ${CMAKE_COMMAND} -E touch ${package}/compiled.stamp
        DEPENDS ${package}/installed.stamp ${SPISOR_WEIVEL_TYPESCRIPT_DIR}/tsconfig.json ${typescript_sources}
        WORKING_DIRECTORY ${package}
        COMMENT "Compiling weivel/typescript into the build tree"
        VERBATIM)
    add_custom_target(forebay_bindings_typescript ALL DEPENDS ${package}/compiled.stamp)

    set(typescript_tests ${CMAKE_CURRENT_SOURCE_DIR}/typescript)
    set(typescript_paths SPISOR_BINDINGS_WEIVEL_TYPESCRIPT=${package})
    forebay_binding_test(bindings_typescript COMMAND ${SPISOR_BINDINGS_NODE} ${typescript_tests}/binding.test.mts
        ENVIRONMENT ${typescript_paths})
    forebay_binding_test(bindings_typescript_cost COMMAND ${SPISOR_BINDINGS_NODE} ${typescript_tests}/cost.test.mts
        ENVIRONMENT ${typescript_paths})
endif()

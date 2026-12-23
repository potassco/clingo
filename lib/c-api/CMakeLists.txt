# [[[header: include
set(ide_header_group "Header Files")
set(header-group
    "include/clingo.h")
source_group("${ide_header_group}" FILES ${header-group})
set(header-group-clingo
    "include/clingo/app.h"
    "include/clingo/ast.h"
    "include/clingo/backend.h"
    "include/clingo/base.h"
    "include/clingo/config.h"
    "include/clingo/control.h"
    "include/clingo/core.h"
    "include/clingo/ground.h"
    "include/clingo/model.h"
    "include/clingo/observe.h"
    "include/clingo/profile.h"
    "include/clingo/propagate.h"
    "include/clingo/script.h"
    "include/clingo/shared.h"
    "include/clingo/solve.h"
    "include/clingo/stats.h"
    "include/clingo/symbol.h"
    "include/clingo/theory.h")
source_group("${ide_header_group}\\clingo" FILES ${header-group-clingo})
set(header
    ${header-group}
    ${header-group-clingo})
# ]]]
# [[[source: src
set(ide_source_group "Source Files")
set(source-group
    "src/ast.cc"
    "src/ast.hh"
    "src/ast_info.cc"
    "src/backend.cc"
    "src/base.cc"
    "src/config.cc"
    "src/control.cc"
    "src/control.hh"
    "src/core.cc"
    "src/core.hh"
    "src/ground.cc"
    "src/lib.cc"
    "src/lib.hh"
    "src/main.cc"
    "src/model.cc"
    "src/observe.cc"
    "src/opts.hh"
    "src/profile.cc"
    "src/propagate.cc"
    "src/script.cc"
    "src/solve.cc"
    "src/stats.cc"
    "src/symbol.cc")
source_group("${ide_source_group}" FILES ${source-group})
set(source
    ${source-group})
# ]]]
# [[[test: tests
set(ide_test_group "Test Files")
set(test-group
    "tests/arguments.cc")
source_group("${ide_test_group}" FILES ${test-group})
set(test
    ${test-group})
# ]]]

set(libtype STATIC)
if(CLINGO_BUILD_SHARED)
    set(libtype SHARED)
endif()

add_library(clingo ${libtype})
add_library(clingo::clingo ALIAS clingo)
potassco_check_headers(TARGET clingo HEADERS ${header})
target_sources(clingo PRIVATE ${header} ${source})
potassco_target_properties(TARGETS clingo FOLDER lib TYPE default)
if(WIN32 AND CLINGO_BUILD_SHARED)
    set(subdirs tests python examples/c examples/cxx)
    get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(is_multi_config)
        set(config_postfix "$<CONFIG>/")
    else()
        set(config_postfix "")
    endif()
    foreach(subdir ${subdirs})
        set(target_dir "${CMAKE_BINARY_DIR}/bin/${subdir}/${config_postfix}")
        add_custom_command(
            TARGET clingo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${target_dir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:clingo>" "${target_dir}")
    endforeach()
endif()

target_include_directories(clingo PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(clingo PRIVATE clingo-control clingo-input clingo-ground clingo-output clingo-core)
if(CLINGO_SANITIZE)
    target_compile_options(clingo INTERFACE "$<INSTALL_INTERFACE:${CLINGO_SANITIZE_COMPILE_OPTIONS}>")
    target_link_options(clingo INTERFACE "$<INSTALL_INTERFACE:${CLINGO_SANITIZE_LINK_OPTIONS}>")
endif()
target_compile_definitions(clingo PRIVATE $<$<CONFIG:Debug>:CLINGO_DEBUG>)
if(CLINGO_USE_VISIBILITY)
    target_compile_definitions(clingo PRIVATE CLINGO_BUILD_LIBRARY)
else()
    target_compile_definitions(clingo PUBLIC CLINGO_NO_VISIBILITY)
endif()
potassco_version_script(clingo "${CLINGO_SOURCE_DIR}/cmake/clingo.map")
if(CLINGO_INSTALL)
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
elseif(DEFINED SKBUILD AND CLINGO_BUILD_SHARED)
    if(APPLE)
        set_target_properties(clingo PROPERTIES INSTALL_NAME_DIR "@loader_path")
    endif()
    install(DIRECTORY include/ DESTINATION clingo-include FILES_MATCHING PATTERN "*.h")
    install(
        TARGETS clingo
        RUNTIME DESTINATION "."
        LIBRARY DESTINATION "."
        ARCHIVE DESTINATION ".")
endif()

potassco_git_hash(clingo)
target_link_libraries(clingo PRIVATE $<BUILD_INTERFACE:clingo-hash>)

if(CLINGO_BUILD_TESTS)
    add_executable(test_clingo-c-api)
    target_sources(test_clingo-c-api PRIVATE ${test})
    potassco_target_properties(TARGETS test_clingo-c-api FOLDER test SUBDIR tests)
    target_link_libraries(test_clingo-c-api PRIVATE clingo Catch2::Catch2WithMain)
    catch_discover_tests(test_clingo-c-api DL_PATH "$<TARGET_FILE_DIR:clingo>")
endif()

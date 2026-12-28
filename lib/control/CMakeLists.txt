# [[[header: include
set(ide_header_group "Header Files")
set(header-group-clingo-control
    "include/clingo/control/aggregate.hh"
    "include/clingo/control/base.hh"
    "include/clingo/control/condlit.hh"
    "include/clingo/control/config.hh"
    "include/clingo/control/context.hh"
    "include/clingo/control/controller.hh"
    "include/clingo/control/fwd.hh"
    "include/clingo/control/grounder.hh"
    "include/clingo/control/literal.hh"
    "include/clingo/control/options.hh"
    "include/clingo/control/parse.hh"
    "include/clingo/control/script.hh"
    "include/clingo/control/solve.hh"
    "include/clingo/control/statement.hh"
    "include/clingo/control/term.hh"
    "include/clingo/control/theory.hh")
source_group("${ide_header_group}\\clingo\\control" FILES ${header-group-clingo-control})
set(header
    ${header-group-clingo-control})
# ]]]
# [[[source: src
set(ide_source_group "Source Files")
set(source-group
    "src/aggregate.cc"
    "src/condlit.cc"
    "src/config.cc"
    "src/context.cc"
    "src/controller.cc"
    "src/grounder.cc"
    "src/statement.cc"
    "src/term.cc"
    "src/theory.cc")
source_group("${ide_source_group}" FILES ${source-group})
set(source
    ${source-group})
# ]]]
# [[[test: tests
set(ide_test_group "Test Files")
set(test-group
    "tests/logger.cc"
    "tests/solve.cc"
    "tests/text.cc")
source_group("${ide_test_group}" FILES ${test-group})
set(test
    ${test-group})
# ]]]

add_library(clingo-control OBJECT)
potassco_check_headers(TARGET clingo-control HEADERS ${header})
target_sources(clingo-control PRIVATE ${header} ${source})
potassco_target_properties(TARGETS clingo-control FOLDER lib TYPE extra)
target_include_directories(clingo-control PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(clingo-control PUBLIC clingo-input clingo-ground clingo-output libclasp)

if(CLINGO_BUILD_TESTS)
    add_executable(test_clingo-control)
    target_sources(test_clingo-control PRIVATE ${test})
    potassco_target_properties(TARGETS test_clingo-control FOLDER test SUBDIR tests)
    target_include_directories(test_clingo-control PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(test_clingo-control PRIVATE
        clingo-control clingo-input clingo-ground clingo-output clingo-core Catch2::Catch2WithMain)
    catch_discover_tests(test_clingo-control DL_PATH "$<TARGET_FILE_DIR:clingo>")
endif()

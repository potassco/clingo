# Test that applications can run python scripts using an installed clingo.
cmake_minimum_required(VERSION 3.22)
project(test-app C)

find_package(clingo REQUIRED CONFIG)

set(tests "${CMAKE_CURRENT_SOURCE_DIR}/../../../app/tests")
add_executable(test-app "${tests}/register.c")
target_link_libraries(test-app PRIVATE clingo::clingo-python)

enable_testing()
# NOTE: python has to be found without selecting it
add_test(NAME test-app COMMAND "${CMAKE_COMMAND}"
    "-DCLINGO=$<TARGET_FILE:test-app>"
    "-DPROGRAM=${tests}/python.lp"
    -P "${tests}/python.cmake")
set_tests_properties(test-app PROPERTIES TIMEOUT 60)

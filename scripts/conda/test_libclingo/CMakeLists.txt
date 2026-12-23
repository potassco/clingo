# Test that the libclingo package is complete and does not contain files
# belonging to the other packages.
#
# NOTE: Misplaced files would otherwise go unnoticed because the other packages
# are always installed together with libclingo.
cmake_minimum_required(VERSION 3.22)
project(test-libclingo NONE)

file(TO_CMAKE_PATH "$ENV{PREFIX}" prefix)
find_package(clingo REQUIRED CONFIG NO_DEFAULT_PATH PATHS "${prefix}" "${prefix}/Library")

get_target_property(include_dirs clingo::clingo INTERFACE_INCLUDE_DIRECTORIES)
find_file(header clingo.h NO_DEFAULT_PATH PATHS ${include_dirs})
find_file(python_header clingo/python.h NO_DEFAULT_PATH PATHS ${include_dirs})
if(NOT header OR NOT python_header)
    message(FATAL_ERROR "the headers are missing")
endif()

file(GLOB_RECURSE misplaced
    "${prefix}/clingo.abi3.so"
    "${prefix}/clingo.pyd"
    "${prefix}/clingo-python-plugin.*")
foreach(program bin/clasp bin/clingo bin/lpconvert)
    foreach(path "${prefix}/${program}" "${prefix}/Library/${program}.exe")
        if(EXISTS "${path}")
            list(APPEND misplaced "${path}")
        endif()
    endforeach()
endforeach()
if(NOT TARGET clingo::clingo-python)
    message(FATAL_ERROR "the library to run python scripts is missing")
endif()
if(misplaced)
    list(JOIN misplaced "\n  " misplaced)
    message(FATAL_ERROR "files of other packages:\n  ${misplaced}")
endif()

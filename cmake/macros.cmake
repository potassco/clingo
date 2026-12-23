find_package(Git QUIET)

# Generate a lexer from the given re2c grammar.
#
# The path of the grammar is relative to the current source directory. The
# output goes to the same path in the binary directory; its name is stored in
# RE2C_<name>_OUTPUT. Start conditions are enabled for the extension xch.
function(potassco_re2c_lexer grammar)
    cmake_path(GET grammar PARENT_PATH directory)
    cmake_path(GET grammar STEM name)
    cmake_path(GET grammar EXTENSION extension)
    set(options)
    if(extension STREQUAL ".xch")
        set(options -c)
    endif()
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/${grammar}")
    set(output_directory "${CMAKE_CURRENT_BINARY_DIR}/${directory}")
    set(output "${output_directory}/${name}.hh")
    set(header "${output_directory}/${name}_h.hh")
    file(MAKE_DIRECTORY "${output_directory}")
    add_custom_command(
        OUTPUT "${output}" "${header}"
        COMMAND "${RE2C_EXECUTABLE}" ${options} --header "${header}" -o "${output}" "${input}"
        DEPENDS "${input}"
        COMMENT "Generating re2c lexer ${name}.hh"
        VERBATIM)
    set("RE2C_${name}_OUTPUT" "${output}" PARENT_SCOPE)
endfunction()

# Set common properties of the given targets and register them for installation.
#
# The outputs go to the bin and lib directories of the build tree (or the given
# SUBDIR of them). If <PROJECT_NAME>_INSTALL is set, targets of TYPE default are
# installed and added to the export set <project-name>-targets. The same holds
# for targets of TYPE extra unless <PROJECT_NAME>_BUILD_SHARED is set.
function(potassco_target_properties)
    set(options)
    set(single_values FOLDER TYPE SUBDIR)
    set(multi_values TARGETS)
    cmake_parse_arguments(arg "${options}" "${single_values}" "${multi_values}" ${ARGV})

    string(TOLOWER "${PROJECT_NAME}" project_lower)

    set(binary_subdir "bin")
    set(library_subdir "lib")
    if(arg_SUBDIR)
        set(binary_subdir "bin/${arg_SUBDIR}")
        set(library_subdir "lib/${arg_SUBDIR}")
    endif()

    if(arg_FOLDER)
        set_target_properties(${arg_TARGETS} PROPERTIES
            FOLDER "${arg_FOLDER}"
            POSITION_INDEPENDENT_CODE ON
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${binary_subdir}"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${binary_subdir}"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${library_subdir}"
            PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${binary_subdir}")
    endif()

    if(${PROJECT_NAME}_INSTALL AND (arg_TYPE STREQUAL "default" OR
       (arg_TYPE STREQUAL "extra" AND NOT ${PROJECT_NAME}_BUILD_SHARED)))
        install(
            TARGETS ${arg_TARGETS}
            EXPORT ${project_lower}-targets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
endfunction()

# Restrict the symbols exported by the given target using a version script.
#
# The script is only used if <PROJECT_NAME>_USE_VERSION_SCRIPT is set and the
# platform supports it. The path of the script must be absolute.
function(potassco_version_script target script)
    if(${PROJECT_NAME}_USE_VERSION_SCRIPT AND UNIX AND NOT APPLE)
        target_link_options(${target} PRIVATE "LINKER:--version-script=${script}")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${script}")
    endif()
endfunction()

# Check that the given public headers compile on their own.
#
# For each header (relative to the include directory of the target), a
# source file including only that header is generated and compiled in an
# object library linking the target. C headers are compiled as C. The checks
# are not part of the default build; they run with the check-headers target.
function(potassco_check_headers)
    set(options)
    set(single_values TARGET)
    set(multi_values HEADERS)
    cmake_parse_arguments(arg "${options}" "${single_values}" "${multi_values}" ${ARGV})

    if(NOT TARGET check-headers)
        add_custom_target(check-headers)
    endif()

    set(sources)
    foreach(header IN LISTS arg_HEADERS)
        string(REGEX REPLACE "^include/" "" include "${header}")
        if(include MATCHES "\\.h$")
            set(extension "c")
        else()
            set(extension "cc")
        endif()
        string(MAKE_C_IDENTIFIER "${include}" name)
        set(source "${CMAKE_CURRENT_BINARY_DIR}/check-headers/${name}.${extension}")
        file(CONFIGURE OUTPUT "${source}" CONTENT "#include <${include}>\n")
        list(APPEND sources "${source}")
    endforeach()

    set(check "check-headers-${arg_TARGET}")
    add_library(${check} OBJECT EXCLUDE_FROM_ALL ${sources})
    target_link_libraries(${check} PRIVATE ${arg_TARGET})
    set_target_properties(${check} PROPERTIES FOLDER check)
    add_dependencies(check-headers ${check})
endfunction()

# Create the interface library <name>-hash providing the header
# <name>_git_hash.h.
#
# The header defines <NAME>_GIT_HASH as a string literal holding the commit
# hash. The hash is taken from the variable <NAME>_GIT_HASH, the file .git_hash
# in the project's source directory, or git (updated on every build), in this
# order. If none is available, the macro is not defined. Link the library with
# $<BUILD_INTERFACE:...> to keep it out of the export set.
function(potassco_git_hash name)
    string(TOLOWER "${name}" name_lower)
    string(TOUPPER "${name}" name_upper)

    set(target "${name}-hash")
    add_library(${target} INTERFACE)

    set(header_directory
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    set(header_file
        "${header_directory}/${name_lower}_git_hash.h"
    )
    set(git_hash_file
        "${PROJECT_SOURCE_DIR}/.git_hash"
    )
    set(git_hash_var
        "${name_upper}_GIT_HASH"
    )

    # NOTE: the header is only written if its content changes
    set(git_hash "")
    if(DEFINED ${git_hash_var} AND NOT "${${git_hash_var}}" STREQUAL "")
        set(git_hash "${${git_hash_var}}")
    elseif(EXISTS "${git_hash_file}")
        file(READ "${git_hash_file}" git_hash)
        string(STRIP "${git_hash}" git_hash)
    elseif(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        file(MAKE_DIRECTORY "${header_directory}")
        add_custom_target("${target}_git_hash" ALL
            COMMAND "${CMAKE_COMMAND}"
                "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DOUTPUT_FILE=${header_file}"
                "-DNAME=${git_hash_var}"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/write-git-hash.cmake"
            BYPRODUCTS
                "${header_file}"
            VERBATIM)

        add_dependencies("${target}" "${target}_git_hash")
    endif()
    if(NOT TARGET "${target}_git_hash")
        set(contents "#pragma once\n")
        if(NOT git_hash STREQUAL "")
            string(APPEND contents "\n#define ${git_hash_var} \"${git_hash}\"\n")
        endif()
        file(CONFIGURE OUTPUT "${header_file}" CONTENT "${contents}" @ONLY)
    endif()

    target_sources("${target}" INTERFACE "${header_file}")
    target_include_directories("${target}" INTERFACE "${header_directory}")
endfunction()

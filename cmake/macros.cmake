find_package(Git QUIET)

function(re2c_target_or_gen GRAMMAR)
    get_filename_component(directory "${GRAMMAR}" DIRECTORY)
    get_filename_component(filename "${GRAMMAR}" NAME_WE)
    get_filename_component(extension "${GRAMMAR}" EXT)
    set(bin_path "${CMAKE_CURRENT_BINARY_DIR}/${directory}")
    set(gen_path "${CMAKE_CURRENT_SOURCE_DIR}/gen/${directory}")
    file(MAKE_DIRECTORY "${bin_path}")
    if(RE2C_FOUND)
        if (extension STREQUAL ".xch")
            re2c_target(NAME ${filename} INPUT "${CMAKE_CURRENT_SOURCE_DIR}/${GRAMMAR}" OUTPUT "${bin_path}/${filename}.hh" HEADER "${bin_path}/${filename}_h.hh" OPTIONS -c)
        else()
            re2c_target(NAME ${filename} INPUT "${CMAKE_CURRENT_SOURCE_DIR}/${GRAMMAR}" OUTPUT "${bin_path}/${filename}.hh" HEADER "${bin_path}/${filename}_h.hh")
        endif()
        set("RE2C_${filename}_OUTPUT" ${RE2C_${filename}_OUTPUT} PARENT_SCOPE)
        set("RE2C_${filename}_HEADER" ${RE2C_${filename}_HEADER} PARENT_SCOPE)
        # add to gen target
        add_custom_target("gen${gen_count}" DEPENDS "${bin_path}/${filename}.hh")
        add_dependencies(gen "gen${gen_count}")
        math(EXPR gen_count "${gen_count}+1")
        set(gen_count "${gen_count}" PARENT_SCOPE)
    elseif (EXISTS "${gen_path}/${filename}.hh")
        file(COPY "${gen_path}/${filename}.hh" DESTINATION "${bin_path}")
        set("RE2C_${filename}_OUTPUT" "${bin_path}/${filename}.hh" PARENT_SCOPE)
        set("RE2C_${filename}_HEADER" "${bin_path}/${filename}_h.hh" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "re2c lexer generator required but not found")
    endif()
endfunction()

# Set common properties of the given targets and register them for installation.
#
# The outputs go to the bin and lib directories of the build tree (or the given
# SUBDIR of them). Targets of TYPE default are installed if
# <PROJECT_NAME>_INSTALL_DEFAULT is set and targets of TYPE extra if
# <PROJECT_NAME>_INSTALL_EXTRA is set; both are added to the export set
# <project-name>-targets.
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

    get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(is_multi_config)
        set(binary_subdir "${binary_subdir}/$<CONFIG>")
        set(library_subdir "${library_subdir}/$<CONFIG>")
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

    if((arg_TYPE STREQUAL "extra" AND ${PROJECT_NAME}_INSTALL_EXTRA) OR
       (arg_TYPE STREQUAL "default" AND ${PROJECT_NAME}_INSTALL_DEFAULT))
        install(
            TARGETS ${arg_TARGETS}
            EXPORT ${project_lower}-targets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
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

    file(MAKE_DIRECTORY "${header_directory}")
    if(DEFINED ${git_hash_var} AND NOT "${${git_hash_var}}" STREQUAL "")
        file(WRITE "${header_file}"
"#pragma once

#define ${git_hash_var} \"${${git_hash_var}}\"
")
    elseif(EXISTS "${git_hash_file}")
        file(READ "${git_hash_file}" git_hash_from_file)
        string(STRIP "${git_hash_from_file}" git_hash_from_file)
        if(NOT "${git_hash_from_file}" STREQUAL "")
            file(WRITE "${header_file}"
"#pragma once

#define ${git_hash_var} \"${git_hash_from_file}\"
")
        else()
            file(WRITE "${header_file}" "#pragma once\n")
        endif()
    elseif(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        add_custom_target("${target}_git_hash" ALL
            COMMAND "${CMAKE_COMMAND}"
                "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DOUTPUT_FILE=${header_file}"
                "-DNAME=${git_hash_var}"
                -P "${PROJECT_SOURCE_DIR}/cmake/write-git-hash.cmake"
            BYPRODUCTS
                "${header_file}"
            VERBATIM)

        add_dependencies("${target}" "${target}_git_hash")

    else()
        file(WRITE "${header_file}" "#pragma once\n")
    endif()

    target_sources("${target}" INTERFACE "${header_file}")
    target_include_directories("${target}" INTERFACE "${header_directory}")
endfunction()

#
# This module is designed to find/handle re2c binary
#
# Requirement:
#  CMake >= 2.8.3 (for new version of find_package_handle_standard_args)
#
# The following variables will be defined for your use:
#   - RE2C_EXECUTABLE    : re2c (binary) location
#   - RE2C_VERSION       : complete version of re2c (x.y.z)
#   - RE2C_MAJOR_VERSION : major version of re2c
#   - RE2C_MINOR_VERSION : minor version of re2c
#   - RE2C_PATCH_VERSION : patch version of re2c


#=============================================================================
# Copyright (c) 2015, julp
#
# Distributed under the OSI-approved BSD License
#
# This software is distributed WITHOUT ANY WARRANTY; without even the
# implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#=============================================================================

include(FindPackageHandleStandardArgs)

find_program(RE2C_EXECUTABLE NAMES re2c DOC "path to the re2c executable")
mark_as_advanced(RE2C_EXECUTABLE)

if(RE2C_EXECUTABLE)
    execute_process(
        COMMAND "${RE2C_EXECUTABLE}" --vernum
        OUTPUT_VARIABLE RE2C_RAW_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE RE2C_RESULT
    )

    if(RE2C_RESULT EQUAL 0 AND RE2C_RAW_VERSION MATCHES "^[0-9]+")
        math(EXPR RE2C_MAJOR_VERSION "(${RE2C_RAW_VERSION} / 10000) % 100")
        math(EXPR RE2C_MINOR_VERSION "(${RE2C_RAW_VERSION} /   100) % 100")
        math(EXPR RE2C_PATCH_VERSION "(${RE2C_RAW_VERSION} /     1) % 100")
        set(RE2C_VERSION "${RE2C_MAJOR_VERSION}.${RE2C_MINOR_VERSION}.${RE2C_PATCH_VERSION}")
    else()
        message(WARNING "Could not determine re2c version (output: ${RE2C_RAW_VERSION})")
    endif()
endif()

find_package_handle_standard_args(RE2C REQUIRED_VARS RE2C_EXECUTABLE RE2C_VERSION VERSION_VAR RE2C_VERSION)

# [[[header: include
set(ide_header_group "Header Files")
set(header-group-clingo
    "include/clingo/python.h")
source_group("${ide_header_group}\\clingo" FILES ${header-group-clingo})
set(header
    ${header-group-clingo})
# ]]]
# [[[source: src
set(ide_source_group "Source Files")
set(source-group
    "src/app.cc"
    "src/app.hh"
    "src/ast.cc"
    "src/ast.hh"
    "src/backend.cc"
    "src/backend.hh"
    "src/base.cc"
    "src/base.hh"
    "src/clingo.cc"
    "src/clingo.hh"
    "src/collection.cc"
    "src/collection.hh"
    "src/config.cc"
    "src/config.hh"
    "src/control.cc"
    "src/control.hh"
    "src/core.cc"
    "src/core.hh"
    "src/embed.cc"
    "src/ground.cc"
    "src/ground.hh"
    "src/load.cc"
    "src/module.cc"
    "src/plugin.cc"
    "src/plugin.hh"
    "src/propagate.cc"
    "src/propagate.hh"
    "src/script.cc"
    "src/script.hh"
    "src/solve.cc"
    "src/solve.hh"
    "src/stats.cc"
    "src/stats.hh"
    "src/symbol.cc"
    "src/symbol.hh"
    "src/theory.cc"
    "src/theory.hh"
    "src/util.cc"
    "src/util.hh")
source_group("${ide_source_group}" FILES ${source-group})
set(source
    ${source-group})
# ]]]

list(FILTER source EXCLUDE REGEX "/(embed|load|module|plugin)\\.cc$")

# functionality shared between embedded library and standalone module
add_library(clingo-python-objects OBJECT)
target_sources(clingo-python-objects PRIVATE ${source})
potassco_target_properties(TARGETS clingo-python-objects FOLDER lib)
# the bindings use the limited API of Python 3.11 and the corresponding
# stable ABI if FindPython provides it (Development.SABIModule)
#
# NOTE: the limited API is only enabled together with the stable ABI because
# on Windows pyconfig.h then links against python3.lib, which is not
# available otherwise
if(TARGET Python::SABIModule)
    set(pyclingo_python_target Python::SABIModule)
    set(pyclingo_sabi USE_SABI 3.11)
    target_compile_definitions(clingo-python-objects PRIVATE Py_LIMITED_API=0x030b0000)
else()
    set(pyclingo_python_target Python::Module)
    set(pyclingo_sabi "")
endif()
if(WIN32)
    # rely on CMake for linking instead of the pragma in pyconfig.h (Python 3.14+)
    target_compile_definitions(clingo-python-objects PUBLIC Py_NO_LINK_LIB)
endif()
target_link_libraries(clingo-python-objects PRIVATE clingo ${pyclingo_python_target})

# the standalone module
Python_add_library(pyclingo MODULE WITH_SOABI ${pyclingo_sabi} "src/module.cc")
# FindPython may pick the abi3t suffix for Python 3.15 and later but the
# bindings target abi3, which is only compatible with GIL-enabled builds
get_target_property(pyclingo_suffix pyclingo SUFFIX)
if(pyclingo_sabi AND pyclingo_suffix AND NOT Python_FREE_THREADED)
    string(REPLACE ".abi3t" ".abi3" pyclingo_suffix "${pyclingo_suffix}")
    set_target_properties(pyclingo PROPERTIES SUFFIX "${pyclingo_suffix}")
endif()
set_target_properties(pyclingo PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
potassco_target_properties(TARGETS pyclingo FOLDER lib SUBDIR python)
set_target_properties(pyclingo PROPERTIES OUTPUT_NAME "clingo")
target_link_libraries(pyclingo PRIVATE clingo clingo-python-objects)
potassco_version_script(pyclingo "${CLINGO_SOURCE_DIR}/cmake/pyclingo.map")
if(DEFINED SKBUILD OR CLINGO_INSTALL)
    file(GLOB_RECURSE stub_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/stubs/*.pyi")
    set(stubs_dir "${CMAKE_CURRENT_BINARY_DIR}/clingo-stubs")
    add_custom_command(
        OUTPUT "${stubs_dir}.stamp"
        COMMAND "${Python_EXECUTABLE}" "${CLINGO_SOURCE_DIR}/scripts/stubs.py"
            --stubs "${CMAKE_CURRENT_SOURCE_DIR}/stubs" strip --output "${stubs_dir}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${stubs_dir}.stamp"
        DEPENDS ${stub_files} "${CLINGO_SOURCE_DIR}/scripts/stubs.py"
        COMMENT "Stripping overload implementations from the stubs"
        VERBATIM)
    add_custom_target(pyclingo-stubs ALL DEPENDS "${stubs_dir}.stamp")
endif()
if(DEFINED SKBUILD)
    install(DIRECTORY "${stubs_dir}/" DESTINATION clingo-stubs)
    install(TARGETS pyclingo LIBRARY DESTINATION ".")
    if(CLINGO_BUILD_SHARED AND UNIX AND NOT APPLE)
        set_target_properties(pyclingo
            PROPERTIES INSTALL_RPATH "$ORIGIN"
            BUILD_WITH_INSTALL_RPATH TRUE)
    endif()
elseif(CLINGO_INSTALL)
    set(python_install_dir "${PYCLINGO_INSTALL_DIR}")
    if(python_install_dir STREQUAL "")
        set(site_args)
        if(PYCLINGO_INSTALL STREQUAL "user")
            set(site_args --user)
        elseif(PYCLINGO_INSTALL STREQUAL "prefix")
            set(site_args --prefix "${CMAKE_INSTALL_PREFIX}")
        endif()
        execute_process(
            COMMAND "${Python_EXECUTABLE}" "${CLINGO_SOURCE_DIR}/cmake/python-site.py" ${site_args}
            OUTPUT_VARIABLE python_install_dir
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY)
    endif()
    file(TO_CMAKE_PATH "${python_install_dir}" python_install_dir)
    cmake_path(ABSOLUTE_PATH python_install_dir BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}" NORMALIZE)
    message(STATUS "Python module path: ${python_install_dir}")
    # NOTE: relative paths keep the installation relocatable; they can only be
    # used if the module is installed below the prefix
    cmake_path(IS_PREFIX CMAKE_INSTALL_PREFIX "${python_install_dir}" NORMALIZE is_below_prefix)
    set(pyclingo_rpath "${CMAKE_INSTALL_FULL_LIBDIR}")
    if(is_below_prefix)
        file(RELATIVE_PATH pyclingo_rpath "${python_install_dir}" "${CMAKE_INSTALL_FULL_LIBDIR}")
        string(PREPEND pyclingo_rpath "${rpath_origin}/")
        cmake_path(RELATIVE_PATH python_install_dir BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}")
    endif()
    # NOTE: the origin is only set if clingo manages the rpath
    if(rpath_origin)
        set_target_properties(pyclingo PROPERTIES INSTALL_RPATH "${pyclingo_rpath}")
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/INSTALLER" "pip\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/METADATA" "Metadata-Version: 1.1\nName: clingo\nVersion: ${CLINGO_VERSION}\n")
    install(
        FILES "${CMAKE_CURRENT_BINARY_DIR}/INSTALLER" "${CMAKE_CURRENT_BINARY_DIR}/METADATA"
        DESTINATION "${python_install_dir}/clingo-${CLINGO_VERSION}.dist-info")
    install(DIRECTORY "${stubs_dir}/" DESTINATION "${python_install_dir}/clingo-stubs")
    install(TARGETS pyclingo LIBRARY DESTINATION "${python_install_dir}")
endif()

if(CLINGO_BUILD_APP)
    # the library to add support for Python scripts to applications
    #
    # NOTE: there is no version for other applications if clingo is a static
    # library because the plugin or the bindings would add a second copy of it.
    # A static python library cannot be used either because it is typically not
    # built for shared libraries and extension modules need its symbols.
    set(libtype STATIC)
    if(CLINGO_BUILD_SHARED)
        if(NOT CLINGO_LOAD_PYTHON AND Python_LIBRARIES MATCHES "\\.a$" AND NOT Python_LIBRARIES MATCHES "\\.dll\\.a$")
            message(STATUS "Python scripts are only available in clingo because python is a static library")
        else()
            set(libtype SHARED)
        endif()
    endif()
    add_library(clingo-python ${libtype})
    target_sources(clingo-python PRIVATE ${header})
    if(libtype STREQUAL "SHARED")
        add_library(clingo::clingo-python ALIAS clingo-python)
        potassco_target_properties(TARGETS clingo-python FOLDER lib TYPE default)
        if(CLINGO_USE_VISIBILITY)
            set_target_properties(clingo-python PROPERTIES
                CXX_VISIBILITY_PRESET hidden
                VISIBILITY_INLINES_HIDDEN ON)
            target_compile_definitions(clingo-python PRIVATE CLINGO_BUILD_PYTHON_LIBRARY)
        endif()
        potassco_version_script(clingo-python "${CLINGO_SOURCE_DIR}/cmake/pyclingo.map")
        if(CLINGO_INSTALL)
            install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
        endif()
    else()
        potassco_target_properties(TARGETS clingo-python FOLDER lib)
    endif()
    target_include_directories(clingo-python PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(clingo-python PUBLIC clingo)
    potassco_check_headers(TARGET clingo-python HEADERS ${header})
    if(CLINGO_LOAD_PYTHON)
        if(NOT pyclingo_sabi OR Python_FREE_THREADED)
            message(FATAL_ERROR "CLINGO_LOAD_PYTHON requires the stable ABI of a GIL-enabled Python")
        endif()
        # the bindings are in a plugin next to this library, which is
        # loaded together with Python when the first script is executed
        Python_add_library(clingo-python-plugin MODULE ${pyclingo_sabi} "src/plugin.cc" "src/plugin.hh")
        potassco_target_properties(TARGETS clingo-python-plugin FOLDER lib)
        set_target_properties(clingo-python-plugin PROPERTIES
            PREFIX ""
            SUFFIX "${CMAKE_SHARED_MODULE_SUFFIX}"
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON)
        target_link_libraries(clingo-python-plugin PRIVATE clingo clingo-python-objects)
        potassco_version_script(clingo-python-plugin "${CLINGO_SOURCE_DIR}/cmake/pyclingo.map")
        if(CLINGO_INSTALL)
            if(WIN32)
                install(TARGETS clingo-python-plugin LIBRARY DESTINATION "${CMAKE_INSTALL_BINDIR}")
            else()
                install(TARGETS clingo-python-plugin LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}")
            endif()
        endif()

        # Python is searched by name if it is not next to this library
        if(WIN32)
            set(python_library "python${Python_VERSION_MAJOR}${Python_VERSION_MINOR}.dll")
        elseif(APPLE)
            set(python_library "libpython${Python_VERSION_MAJOR}.${Python_VERSION_MINOR}.dylib")
        else()
            set(python_library "libpython${Python_VERSION_MAJOR}.${Python_VERSION_MINOR}.so.1.0")
        endif()
        target_sources(clingo-python PRIVATE "src/load.cc" "src/plugin.hh")
        target_compile_definitions(clingo-python PRIVATE
            CLINGO_PYTHON_LIBRARY="${python_library}"
            CLINGO_PYTHON_PLUGIN="$<TARGET_FILE_NAME:clingo-python-plugin>")
        target_link_libraries(clingo-python PRIVATE ${CMAKE_DL_LIBS})
        add_dependencies(clingo-python clingo-python-plugin)
    else()
        target_sources(clingo-python PRIVATE "src/embed.cc" "src/plugin.cc" "src/plugin.hh")
        target_link_libraries(clingo-python PRIVATE clingo-python-objects $<BUILD_INTERFACE:Python::Python>)
    endif()
endif()

if(CLINGO_BUILD_TESTS)
    add_library(fake_theory MODULE "tests/fake_theory.c")
    potassco_target_properties(TARGETS fake_theory FOLDER lib SUBDIR python)
    set_target_properties(fake_theory PROPERTIES PREFIX "")
    target_link_libraries(fake_theory PRIVATE clingo)

    pytest_discover_tests(
        test_pyclingo
        PYTHON_PATH_PREPEND
            $<TARGET_FILE_DIR:pyclingo>
            "${CLINGO_SOURCE_DIR}/third_party/pytest-cmake/src"
        LIBRARY_PATH_PREPEND
            $<TARGET_FILE_DIR:clingo>
        ENVIRONMENT
            PYCLINGO_FAKE_THEORY=$<TARGET_FILE:fake_theory>
        PROPERTIES TIMEOUT ${CLINGO_PYTHON_TEST_TIMEOUT}
        DEPENDS pyclingo fake_theory)
endif()

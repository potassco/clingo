cmake_minimum_required(VERSION 3.22.1)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/lib/c-api/include/clingo/core.h" CLINGO_VERSION_LINE REGEX "#define CLINGO_VERSION ")
string(REGEX REPLACE "#define CLINGO_VERSION[ \t]+\"([^\"]+)\"" "\\1" CLINGO_VERSION "${CLINGO_VERSION_LINE}")

project(CLINGO VERSION "${CLINGO_VERSION}" LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(macros)
include(CMakeDependentOption)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CheckCXXCompilerFlag)

cmake_dependent_option(CLINGO_BUILD_WEB "compile to javascript with emscripten" OFF "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_MANAGE_RPATH "manage rpath when installing" ON "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_PROFILE "configure profiling" OFF "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_BUILD_TESTS "enable tests" OFF "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_BUILD_APP "build application" ${PROJECT_IS_TOP_LEVEL} "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_BUILD_EXAMPLES "build examples" ${PROJECT_IS_TOP_LEVEL} "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLINGO_INSTALL "install clingo" ${PROJECT_IS_TOP_LEVEL} "NOT DEFINED SKBUILD" OFF)
cmake_dependent_option(CLASP_BUILD_APP "build clasp application" ${PROJECT_IS_TOP_LEVEL} "NOT DEFINED SKBUILD" OFF)

cmake_dependent_option(CLINGO_BUILD_PYTHON "build python module" ON "NOT CLINGO_BUILD_WEB" OFF)
cmake_dependent_option(CLINGO_BUILD_SHARED "build clingo as shared library" ON "NOT EMSCRIPTEN" OFF)
cmake_dependent_option(CLINGO_LOAD_PYTHON "load python on demand in the application instead of linking it" OFF "CLINGO_BUILD_APP;CLINGO_BUILD_PYTHON;CLINGO_BUILD_SHARED" OFF)
cmake_dependent_option(CLINGO_USE_VERSION_SCRIPT "use a version script to hide C++ symbols" ON "CLINGO_BUILD_SHARED" OFF)
cmake_dependent_option(CLINGO_USE_VISIBILITY "enable visibility attributes" ON "CLINGO_BUILD_SHARED" OFF)

set(PYCLINGO_INSTALL "prefix" CACHE STRING "where to install python module: user, system, prefix")
set_property(CACHE PYCLINGO_INSTALL PROPERTY STRINGS user system prefix)
if(NOT PYCLINGO_INSTALL MATCHES "^(user|system|prefix)$")
    message(FATAL_ERROR "PYCLINGO_INSTALL must be user, system, or prefix")
endif()
set(PYCLINGO_INSTALL_DIR "" CACHE STRING "configure where to install the python module.")
set(CLINGO_PYTHON_TEST_TIMEOUT 60 CACHE STRING "timeout in seconds of each python test")
set(CLINGO_SANITIZE "" CACHE STRING "list of sanitizers to instrument the build with, e.g., address;undefined")

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(CLINGO_USE_VISIBILITY)
    set(CMAKE_C_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
endif()

if(CLINGO_BUILD_WEB)
    message(STATUS "Configuring for web")
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR "CLINGO_BUILD_WEB requires the emscripten toolchain (use emcmake)")
    endif()
    # NOTE: the default stack of 64KB is too small for nested terms
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -sENVIRONMENT=worker,node -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=8MB -sINVOKE_RUN=1")
    set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    check_cxx_compiler_flag("-Wc2y-extensions" HAS_WC2Y_EXTENSIONS)
    if(HAS_WC2Y_EXTENSIONS)
        add_compile_options(-Wno-c2y-extensions)
    endif()
endif()

if(CLINGO_MANAGE_RPATH)
    list(FIND CMAKE_PLATFORM_IMPLICIT_LINK_DIRECTORIES "${CMAKE_INSTALL_FULL_LIBDIR}" isSystemDir)
    if(isSystemDir EQUAL -1)
        # NOTE: relative paths keep the installation relocatable; the first
        # one is for libraries and the second one for applications
        set(rpath_origin "$ORIGIN")
        if(APPLE)
            set(rpath_origin "@loader_path")
        endif()
        file(RELATIVE_PATH rpath_libdir "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
        set(CMAKE_INSTALL_RPATH "${rpath_origin}" "${rpath_origin}/${rpath_libdir}")
    endif()
endif()

if(CLINGO_BUILD_PYTHON)
    set(PYTHON_COMPONENTS Interpreter Development.Module)
    set(PYTHON_OPTIONAL_COMPONENTS "")
    if(DEFINED SKBUILD)
        # scikit-build-core sets this to Development.SABIModule when building an abi3 wheel
        list(APPEND PYTHON_COMPONENTS ${SKBUILD_SABI_COMPONENT})
    elseif(${CMAKE_VERSION} VERSION_GREATER_EQUAL "3.26")
        list(APPEND PYTHON_OPTIONAL_COMPONENTS Development.SABIModule)
    endif()
    if(CLINGO_LOAD_PYTHON)
        # only used to test the application
        list(APPEND PYTHON_OPTIONAL_COMPONENTS Development.Embed)
    elseif(CLINGO_BUILD_APP)
        list(APPEND PYTHON_COMPONENTS Development.Embed)
    endif()
    find_package(Python 3.11 REQUIRED COMPONENTS ${PYTHON_COMPONENTS} OPTIONAL_COMPONENTS ${PYTHON_OPTIONAL_COMPONENTS})
endif()

if(EMSCRIPTEN)
    message(STATUS "Configuring for emscripten")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fwasm-exceptions")
endif()

if(CLINGO_BUILD_TESTS)
    set(LIB_POTASSCO_SETUP_CATCH2 TRUE)
    enable_testing()
endif()

if(CLINGO_PROFILE)
    find_package(Gperftools REQUIRED)
endif()

if(MSVC)
    # NOTE: sources and string literals are UTF-8 independent of the code page;
    # the conforming preprocessor tokenizes raw string literals in macro
    # arguments correctly, which older toolsets fail to do by default
    add_compile_options(/bigobj /utf-8 /Zc:preprocessor)
endif()

if(CLINGO_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "CLINGO_SANITIZE is not supported with MSVC")
    endif()
    # NOTE: the options apply to all targets including the third party
    # libraries; they are also added to the interface of the clingo library
    # so that projects using an instrumented clingo are instrumented, too
    list(JOIN CLINGO_SANITIZE "," clingo_sanitizers)
    set(CLINGO_SANITIZE_COMPILE_OPTIONS "-fsanitize=${clingo_sanitizers}" -fno-omit-frame-pointer)
    set(CLINGO_SANITIZE_LINK_OPTIONS "-fsanitize=${clingo_sanitizers}")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # NOTE: the vptr check needs the C++ part of clang's runtime, which is
        # neither linked into C programs nor part of the shared ASan runtime
        # preloaded into Python
        list(APPEND CLINGO_SANITIZE_COMPILE_OPTIONS -fno-sanitize=vptr)
        list(APPEND CLINGO_SANITIZE_LINK_OPTIONS -fno-sanitize=vptr)
    endif()
    add_compile_options(${CLINGO_SANITIZE_COMPILE_OPTIONS})
    add_link_options(${CLINGO_SANITIZE_LINK_OPTIONS})
    message(STATUS "Sanitizers: ${clingo_sanitizers}")
endif()

find_package(RE2C "3.0" REQUIRED)

add_subdirectory(third_party)
add_subdirectory(lib libclingo)
if(CLINGO_BUILD_EXAMPLES)
    add_subdirectory(examples/c-api)
    add_subdirectory(examples/cxx-api)
endif()
if(CLINGO_BUILD_APP)
    add_subdirectory(app)
endif()
if(CLINGO_BUILD_WEB)
    add_subdirectory(web)
endif()

if(CLINGO_INSTALL)
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/clingo-config.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/clingo-config.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/clingo"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/clingo-config-version.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(
        FILES
            "${CMAKE_CURRENT_BINARY_DIR}/clingo-config.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/clingo-config-version.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/clingo"
    )
    install(EXPORT clingo-targets
        FILE clingo-targets.cmake
        NAMESPACE clingo::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/clingo"
    )
endif()

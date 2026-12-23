# [[[source: .
set(ide_source_group "Source Files")
set(source-group
    "main.cc")
source_group("${ide_source_group}" FILES ${source-group})
set(source
    ${source-group})
# ]]]

add_executable(clingo-app)
target_sources(clingo-app PRIVATE ${source})
if (MSVC)
    # NOTE: command line arguments are only UTF-8 encoded with this manifest
    target_sources(clingo-app PRIVATE clingo.manifest)
endif()
potassco_target_properties(TARGETS clingo-app FOLDER exe)
if(CLINGO_INSTALL_DEFAULT)
    # NOTE: the application is not exported because it is not necessarily
    # installed together with the library
    install(TARGETS clingo-app RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
# NOTE: we set the archive output directory to avoid conflicts with the generated implib
set_target_properties(clingo-app PROPERTIES OUTPUT_NAME clingo ARCHIVE_OUTPUT_DIRECTORY .)
target_include_directories(clingo-app PRIVATE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)
target_link_libraries(clingo-app PRIVATE clingo clingo-python)
if(CLINGO_BUILD_PYTHON)
    target_compile_definitions(clingo-app PRIVATE CLINGO_PYTHON_ENABLED)
endif()
set_target_properties(clingo-app PROPERTIES IMPORTED_IMPLIB clingo-app.lib)

if(CLINGO_BUILD_TESTS AND TARGET Python::Python)
    if(CLINGO_LOAD_PYTHON)
        # NOTE: Python is not installed next to the library in the build tree
        set(python_library "$<TARGET_FILE:Python::Python>")
    endif()
    if(NOT CLINGO_LOAD_PYTHON OR NOT Python_LIBRARIES MATCHES "\\.a$")
        # an application other than clingo using the library
        add_executable(test_clingo-python-app "tests/register.c")
        potassco_target_properties(TARGETS test_clingo-python-app FOLDER test)
        target_link_libraries(test_clingo-python-app PRIVATE clingo-python)
        foreach(target clingo-app test_clingo-python-app)
            add_test(NAME "test_python-script-${target}" COMMAND "${CMAKE_COMMAND}"
                "-DCLINGO=$<TARGET_FILE:${target}>"
                "-DPROGRAM=${CMAKE_CURRENT_SOURCE_DIR}/tests/python.lp"
                "-DPYTHON_LIBRARY=${python_library}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/python.cmake")
            set_tests_properties("test_python-script-${target}" PROPERTIES TIMEOUT 60)
        endforeach()
    endif()
endif()

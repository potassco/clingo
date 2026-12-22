# Run a program with a script and check the output and the exit code.
#
# NOTE: checking the exit code detects crashes while finalizing Python

if(PYTHON_LIBRARY)
    set(ENV{CLINGO_PYTHON_LIBRARY} "${PYTHON_LIBRARY}")
endif()
execute_process(
    COMMAND "${CLINGO}" --outf=3 "${PROGRAM}"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    RESULT_VARIABLE code)
if(NOT code STREQUAL "10" OR NOT output MATCHES "{\"result\": \"SAT\"}")
    message(FATAL_ERROR "unexpected result: ${code}\n${output}\n${error}")
endif()

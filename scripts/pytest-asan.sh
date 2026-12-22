#!/bin/bash
#
# Run pytest with a clingo module built with clang's address sanitizer.
#
# The Python interpreter is not instrumented, so the runtime of the sanitizer
# has to be preloaded. To also use it for discovering and running tests with
# CMake, pass -DPYTEST_EXECUTABLE=<path to this script> when configuring.
#
# The compiler and pytest can be selected with the variables CC and PYTEST.

set -euo pipefail

cc="${CC:-clang}"
runtime=""
# the name of the runtime depends on how clang was packaged
for name in "libclang_rt.asan-$(uname -m).so" "libclang_rt.asan.so"; do
    path="$("${cc}" -print-file-name="${name}")"
    if [[ -e "${path}" ]]; then
        runtime="${path}"
        break
    fi
done
if [[ -z "${runtime}" ]]; then
    echo "address sanitizer runtime of ${cc} not found" >&2
    exit 1
fi

# NOTE: the interpreter does not release all of its memory at exit
export ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}detect_leaks=0"
export LD_PRELOAD="${runtime}${LD_PRELOAD:+:${LD_PRELOAD}}"
exec "${PYTEST:-pytest}" "$@"

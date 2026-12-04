#!/usr/bin/env bash
# Measure source-based coverage with the build from `make coverage`.
#
# usage: scripts/coverage.sh [-f <clingo5>] [-s <seeds>] [<path>...]
#
# Runs ctest and the Python tests with profiling enabled; with -f, also runs
# the parser fuzzers (parse.py, aspif.py and tgen.py) for the given number of
# seeds per fuzzer (default 400; a quarter for the slower aspif.py) against the
# given clingo 5 binary ("-" to skip the comparison; tgen.py needs clingo 5).
# Profiles are merged into build/coverage/cov.profdata, an HTML
# report is written to build/coverage/html, and a per-file summary of the given
# source paths (default lib/input/src) is printed.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
build=$root/build/coverage
c5=""
seeds=400
while getopts "f:s:" opt; do
    case $opt in
        f) c5=$OPTARG ;;
        s) seeds=$OPTARG ;;
        *) exit 1 ;;
    esac
done
shift $((OPTIND - 1))
paths=("$@")
[[ ${#paths[@]} -eq 0 ]] && paths=(lib/input/src)

[[ -x $build/bin/clingo ]] || { echo "run 'make coverage' first" >&2; exit 1; }

# use the LLVM tools matching the compiler of the build
cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$build/CMakeCache.txt")
suffix=${cxx##*clang++}
profdata=llvm-profdata$suffix
cov=llvm-cov$suffix

raw=$build/profraw
rm -rf "$raw"
mkdir -p "$raw"
# %8m merges the profiles of all processes into a pool of files per binary
export LLVM_PROFILE_FILE=$raw/cov-%8m.profraw

echo "running ctest"
ctest --test-dir "$build" -j"$(nproc)" --output-on-failure | tail -n 3
echo "running python tests"
(cd "$root/lib/python-api/tests" && PYTHONPATH=$build/bin/python python3 -m pytest -q | tail -n 1)
if [[ -n $c5 ]]; then
    echo "running fuzzers"
    chunks=4 size=$(((seeds + 3) / 4))
    for ((i = 0; i < chunks; ++i)); do
        a=$((i * size)) b=$(((i + 1) * size))
        (cd "$root/fuzz" && python3 parse.py "$build/bin/clingo" "$c5" $a $b | tail -n 1) &
        (cd "$root/fuzz" && python3 aspif.py "$build/bin/clingo" "$c5" $((a / 4)) $((b / 4)) | tail -n 1) &
        if [[ $c5 != - ]]; then
            (cd "$root/fuzz" && python3 tgen.py "$build/bin/clingo" "$c5" $a $b | tail -n 1) &
        fi
    done
    wait
fi

"$profdata" merge -sparse "$raw"/*.profraw -o "$build/cov.profdata"

# every instrumented binary and library
objects=()
while IFS= read -r f; do
    objects+=(-object "$f")
done < <(find "$build/bin" -type f \( -perm -u+x -o -name '*.so' \) -exec sh -c 'file -b "$1" | grep -q ELF' _ {} \; -print)

ignore='(third_party|/tests/|/build/|_deps)'
"$cov" show "${objects[@]:1}" -instr-profile="$build/cov.profdata" -format=html \
    -output-dir="$build/html" -ignore-filename-regex="$ignore" -show-line-counts-or-regions >/dev/null
"$cov" report "${objects[@]:1}" -instr-profile="$build/cov.profdata" -ignore-filename-regex="$ignore" \
    "${paths[@]/#/$root/}" | sed "s|$root/||"
echo "html report: $build/html/index.html"

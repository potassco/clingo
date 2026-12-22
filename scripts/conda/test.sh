#!/bin/bash
#
# Install the clingo package from a local channel together with different Python
# versions and test it.
#
# usage: test.sh <channel> <version>...

set -euo pipefail

channel="$1"
shift

root="$(dirname "$0")/../.."
# NOTE: the shell function is not available in scripts
conda="${CONDA_EXE:-conda}"

for version in "$@"; do
    echo "testing with python ${version}"
    env="clingo-test-${version}"
    "${conda}" create -y -n "${env}" --override-channels --strict-channel-priority \
        -c "${channel}" -c conda-forge "python=${version}" clingo pytest
    "${conda}" run -n "${env}" --no-capture-output python "${root}/scripts/conda/run_test.py"
    "${conda}" run -n "${env}" --no-capture-output python -m pytest -q "${root}/lib/python-api/tests"
done

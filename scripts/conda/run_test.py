"""
Test that an installed clingo package works with the running Python version.

The script is run by conda-build and by test.sh.
"""

import os
import subprocess
import sys
from importlib.metadata import version
from importlib.util import find_spec
from tempfile import TemporaryDirectory

VERSION = ".".join(map(str, sys.version_info[:2]))

PROGRAM = """
#script (python)
import os, sys
from clingo.symbol import String

# the application must not use the python of another environment
assert os.path.samefile(sys.prefix, os.environ["CLINGO_TEST_PREFIX"])

def version(lib):
    return String(lib, ".".join(map(str, sys.version_info[:2])))
#end.

version(@version()).
"""


def run(code: int, *args: str) -> str:
    """
    Run a command, check its exit code, and return its output.
    """
    env = {**os.environ, "CLINGO_TEST_PREFIX": sys.prefix}
    res = subprocess.run(
        args, capture_output=True, text=True, check=False, timeout=60, env=env
    )
    print(res.stdout, res.stderr, sep="\n")
    # NOTE: this also detects crashes while finalizing Python
    assert res.returncode == code
    return res.stdout


def main() -> None:
    """
    Run the application and the module with a script.
    """
    # the stubs and the metadata are installed together with the module
    assert version("clingo")
    assert find_spec("clingo-stubs") is not None
    with TemporaryDirectory() as tmp:
        name = os.path.join(tmp, "test.lp")
        with open(name, "w", encoding="utf-8") as file:
            file.write(PROGRAM)
        module = "import clingo.app, sys; sys.exit(clingo.app._pyclingo())"
        for cmd in (["clingo"], [sys.executable, "-c", module]):
            assert f'version("{VERSION}")' in run(30, *cmd, name)
            assert f"python version {VERSION}." in run(0, *cmd, "--version")


if __name__ == "__main__":
    main()

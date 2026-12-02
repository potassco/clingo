"""
Unit tests for format strings.

The format specifications follow Python's format specification mini-language,
so the expected results are computed with Python's format function. There are
two known deviations, which are not tested here: type `s` is the default for
all symbols, and an explicit `-` sign cannot be distinguished from the
default.
"""

import itertools

from clingo import ast
from clingo.control import Control
from clingo.core import Library

VALUES: list[int | str] = [
    0,
    7,
    -7,
    65,
    255,
    1234567,
    -1234567,
    10**25,
    -(10**25),
    "ab",
    "\u00e4b",
    "",
]

SPECS = [
    "".join(parts)
    for parts in itertools.product(
        ["", "<", ">", "^", "=", "*<", "0=", "x^"],
        ["", "+", " "],
        ["", "#"],
        ["", "0"],
        ["", "7", "12"],
        ["", ",", "_"],
        ["", "b", "c", "d", "o", "x", "X"],
    )
]


def python_format(value: int | str, spec: str) -> str | None:
    """
    Format the value with Python or return None if this fails.
    """
    try:
        return format(value, spec)
    except (ValueError, OverflowError):
        return None


def clingo_value(value: int | str) -> str:
    """
    Get the clingo representation of the value.
    """
    return str(value) if isinstance(value, int) else f'"{value}"'


class TestFormat:
    # pylint: disable=attribute-defined-outside-init
    """
    Tests for format strings.
    """

    def setup_method(self, method):
        """
        Create lib.
        """
        assert method is not None
        self.messages: list[str] = []
        self._lib = Library(logger=lambda _, msg: self.messages.append(msg))

    def teardown_method(self, method):
        """
        Destroy lib.
        """
        assert method is not None
        self._lib = None

    @property
    def lib(self) -> Library:
        """
        Get the library object.
        """
        assert self._lib is not None
        return self._lib

    def is_valid(self, spec: str) -> bool:
        """
        Check if clingo accepts the given specification.
        """
        try:
            ast.parse_term(self.lib, f'f"{{X:{spec}}}"')
            return True
        except RuntimeError:
            return False

    def test_format(self):
        """
        Compare formatting numbers and strings with Python.
        """
        valid = [spec for spec in SPECS if self.is_valid(spec)]
        # specifications rejected by clingo are rejected by Python, too
        for spec in SPECS:
            if spec not in valid:
                assert all(python_format(v, spec) is None for v in VALUES), spec

        prg = [f"v({i},{clingo_value(v)})." for i, v in enumerate(VALUES)]
        prg.extend(
            f'r({i},J,f"{{X:{spec}}}") :- v(J,X).' for i, spec in enumerate(valid)
        )
        ctl = Control(self.lib)
        ctl.parse_string("\n".join(prg) + "\n#show r/3.")
        ctl.ground()
        result: dict[tuple[str, int | str], str] = {}

        def on_model(mdl):
            for sym in mdl.symbols(shown=True):
                i, j, s = sym.arguments
                result[(valid[i.number], VALUES[j.number])] = s.string

        ctl.solve(on_model=on_model)
        # NOTE: failing formats yield no atoms
        expected = {
            (spec, value): res
            for spec in valid
            for value in VALUES
            if (res := python_format(value, spec)) is not None
        }
        assert result == expected

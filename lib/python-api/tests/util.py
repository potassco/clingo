"""
Utilities for testing.
"""

import sys
from collections.abc import Callable

import pytest
from clingo.core import Logger, Message, MessageCode
from clingo.solve import Model
from clingo.symbol import Symbol

# WebAssembly platforms like Pyodide support neither threads nor processes.
WASM = sys.platform in ("emscripten", "wasi")

needs_threads = pytest.mark.skipif(WASM, reason="threads are not supported")
needs_processes = pytest.mark.skipif(WASM, reason="processes are not supported")

# PyPy does not finalize objects as soon as the last reference is dropped and
# might not collect cycles through extension types.
needs_cpython_gc = pytest.mark.skipif(
    sys.implementation.name == "pypy", reason="depends on CPython's garbage collection"
)


def format_message(msg: Message) -> str:
    """
    Format a message like clingo does when printing to stderr.
    """
    if msg.code < MessageCode.Info:
        kind = msg.code.name.lower()
    elif msg.code < MessageCode.Warn:
        kind = "info"
    elif msg.code < MessageCode.Error:
        kind = "warning"
    else:
        kind = "error"
    lines = [(msg.text, msg.location, kind)]
    lines.extend((note.text, note.location, "note") for note in msg.notes)
    return "\n".join(
        f"{loc}: {k}: {text}" if loc is not None else f"{k}: {text}"
        for text, loc, k in lines
    )


def function_logger(fun: Callable[[MessageCode, str], None]) -> Logger:
    """
    Create a logger without limit forwarding formatted messages to a function.
    """
    return Logger(lambda msg: fun(msg.code, format_message(msg)), limit=0)


class MCB:
    """
    Helper to intercept symbols while solving.
    """

    _syms: list[list[Symbol]]

    def __init__(self) -> None:
        self._syms = []
        self.cleared = False

    def __call__(self, mdl: Model):
        if not self.cleared and mdl.optimality_proven:
            self.cleared = True
            self._syms.clear()
        self._syms.append(sorted(mdl.symbols(shown=True)))

    @property
    def symbols(self) -> list[list[str]]:
        """
        Get the collected symbols.
        """
        return [[str(sym) for sym in syms] for syms in sorted(self._syms)]

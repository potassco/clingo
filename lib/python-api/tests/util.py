"""
Utilities for testing.
"""

import sys
from collections.abc import Callable

import pytest
from clingo.core import Location, Logger, MessageType
from clingo.solve import Model
from clingo.symbol import Symbol

# WebAssembly platforms like Pyodide support neither threads nor processes.
WASM = sys.platform in ("emscripten", "wasi")

needs_threads = pytest.mark.skipif(WASM, reason="threads are not supported")
needs_processes = pytest.mark.skipif(WASM, reason="processes are not supported")


def format_message(
    code: MessageType,
    message: str,
    location: Location | None,
    notes: list[tuple[str, Location | None]],
) -> str:
    """
    Format a message like clingo does when printing to stderr.
    """
    if code < MessageType.Info:
        kind = code.name.lower()
    elif code < MessageType.Warn:
        kind = "info"
    elif code < MessageType.Error:
        kind = "warning"
    else:
        kind = "error"
    lines = [(message, location, kind)] + [(m, l, "note") for m, l in notes]
    return "\n".join(
        f"{l}: {k}: {m}" if l is not None else f"{k}: {m}" for m, l, k in lines
    )


def function_logger(fun: Callable[[MessageType, str], None]) -> Logger:
    """
    Create a logger without limit forwarding formatted messages to a function.
    """
    return Logger(
        lambda code, msg, loc, notes: fun(code, format_message(code, msg, loc, notes)),
        limit=0,
    )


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

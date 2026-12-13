"""
Unit tests for clingo.core module.
"""

import pytest
from clingo.control import Control
from clingo.core import Library, LogLevel, MessageType, version
from clingo.ground import GroundResult
from clingo.symbol import Function, Number, Symbol


class TestCore:
    """
    Unit tests for clingo.core module.
    """

    def test_version(self):
        """
        Test the version function.
        """
        assert version() >= (6, 0, 0)

    def test_library(self):
        """
        Test library creation.
        """
        assert Library() is not None

    def test_configure_collection(self):
        """
        Test automatic garbage collection while grounding.
        """
        lib = Library()
        lib.configure_collection(1, minimum=100)
        # NOTE: symbol objects keep their symbols alive across collections
        kept = Function(lib, "f", [Function(lib, "g", [Number(lib, 1)])])
        ctl = Control(lib)
        ctl.parse_string("""
            r(0). r(N+1) :- r(N), N < 50, t(N,1).
            d(1..20).
            t(N,Y) :- r(N), d(Y), (N,Y,(Y,N)) != (0,0), f(N,(N,Y)) != g(Y).
            #show r/1.
            """)
        ctl.ground()
        models: list[list[str]] = []
        ctl.solve(
            on_model=lambda m: models.append(
                sorted(str(s) for s in m.symbols(shown=True))
            )
        )
        assert models == [sorted(f"r({i})" for i in range(51))]
        assert str(kept) == "f(g(1))"
        lib.configure_collection(0, 0)
        # NOTE: nothing uses the library's symbols, so the collection runs now
        assert lib.collect_symbols()
        assert str(kept) == "f(g(1))"
        with pytest.raises(ValueError):
            lib.configure_collection(-1)
        with pytest.raises(ValueError):
            lib.configure_collection(float("inf"))

    def test_collect_script_results(self):
        """
        Test collections while grounding with script results.
        """

        class Context:
            """
            Create big numbers and functions only held by the grounder.
            """

            def f(self, x: Symbol) -> Symbol:
                return Number(lib, x.number * 1000000000000)

            def g(self, x: Symbol) -> Symbol:
                return Function(lib, "h", [Number(lib, x.number * 1000000000000)])

        lib = Library()
        lib.configure_collection(0.1, minimum=1)
        ctl = Control(lib)
        ctl.parse_string("""
            d(1..20).
            s(S) :- S = #sum { X,Y : d(Y), X = @f(Y) }.
            c :- X > 5000000000000 : d(Y), h(X) = @g(Y).
            e(X) :- d(Y), h(X) = @g(Y), X < 3000000000000.
            #show s/1. #show c/0. #show e/1.
            """)
        ctl.ground(context=Context())
        models: list[list[str]] = []
        ctl.solve(
            on_model=lambda m: models.append(
                sorted(str(s) for s in m.symbols(shown=True))
            )
        )
        assert models == [
            ["e(1000000000000)", "e(2000000000000)", "s(210000000000000)"]
        ]
        assert lib.collect_symbols()

    def test_collect_script_error(self):
        """
        Test collections after grounding failed in a script function.
        """

        class Context:
            """
            Fail after creating some big numbers.
            """

            def f(self, x: Symbol) -> Symbol:
                if x.number > 10:
                    raise RuntimeError("f")
                return Number(lib, x.number * 1000000000000)

        lib = Library()
        lib.configure_collection(0.1, minimum=1)
        kept = Number(lib, 1000000000000)
        ctl = Control(lib)
        ctl.parse_string("""
            d(1..20). e(X) :- d(Y), X = @f(Y).
            """)
        with pytest.raises(RuntimeError):
            ctl.ground(context=Context())
        assert lib.collect_symbols()
        assert str(kept) == "1000000000000"
        with pytest.raises(RuntimeError):
            ctl.ground()

    def test_collect_unsat(self):
        """
        Test collections after grounding stopped at an unsatisfiable step.
        """
        lib = Library()
        lib.configure_collection(0.1, minimum=1)
        ctl = Control(lib)
        ctl.parse_string("""
            d(1..20). e(X*1000000000000) :- d(X).
            #program p. :- e(X), X > 2000000000000.
            """)
        assert ctl.ground() == GroundResult.Ok
        assert ctl.ground([("p", [])]) == GroundResult.Unsatisfiable
        assert lib.collect_symbols()
        assert ctl.solve().unsatisfiable

    def test_report(self):
        """
        Test reporting messages via the logger of a library.
        """
        messages: list[tuple[MessageType, str]] = []
        lib = Library(
            log_level=LogLevel.Warn,
            logger=lambda code, msg: messages.append((code, msg)),
        )
        lib.report(MessageType.Warn, "test")
        lib.report(MessageType.Info, "test")
        assert messages == [(MessageType.Warn, "warning: test")]
        with pytest.raises(ValueError):
            lib.report(42, "test")  # type: ignore

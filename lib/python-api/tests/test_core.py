"""
Unit tests for clingo.core module.
"""

import gc
import sys
import weakref

import pytest
from clingo import ast
from clingo.control import Control
from clingo.core import Library, Logger, MessageType, version
from clingo.ground import GroundResult
from clingo.symbol import Function, Number, Symbol, parse_term


class CheckLogger(Logger):
    """
    Logger recording checked and logged messages, rejecting the given types.
    """

    def __init__(self, reject: set[MessageType]) -> None:
        super().__init__()
        self.reject = reject
        self.checked: list[MessageType] = []
        self.logged: list[tuple[MessageType, str]] = []

    def check(self, message_type: MessageType) -> bool:
        self.checked.append(message_type)
        return message_type not in self.reject

    def log(self, message_type: MessageType, message: str) -> None:
        self.logged.append((message_type, message))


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

    def test_logger_check(self):
        """
        Test that check selects the messages passed to log.
        """
        logger = CheckLogger({MessageType.OperationUndefined})
        ctl = Control(Library(), logger=logger)
        ctl.parse_string("p(1/0). q :- r.")
        ctl.ground()
        assert sorted(logger.checked) == [
            MessageType.OperationUndefined,
            MessageType.AtomUndefined,
        ]
        assert [code for code, _ in logger.logged] == [MessageType.AtomUndefined]

    def test_logger_options(self):
        """
        Test that options select messages before check is called.
        """
        logger = CheckLogger(set())
        ctl = Control(Library(), ["--info=no-atom-undefined"], logger)
        ctl.parse_string("p(1/0). q :- r.")
        ctl.ground()
        assert logger.checked == [MessageType.OperationUndefined]

    def test_logger_error(self):
        """
        Test that errors are logged without calling check.
        """
        lib = Library()
        logger = CheckLogger({MessageType.Error})
        with pytest.raises(RuntimeError):
            parse_term(lib, "f(", logger)
        with pytest.raises(RuntimeError):
            ast.parse_string(lib, "a :- (.", lambda stm: None, logger=logger)
        assert not logger.checked
        assert [code for code, _ in logger.logged] == [MessageType.Error] * 2

    def test_logger_default(self):
        """
        Test that the base class requires log and accepts all messages.
        """
        logger = Logger()
        assert logger.check(MessageType.Info)
        with pytest.raises(NotImplementedError):
            logger.log(MessageType.Info, "test")
        with pytest.raises(TypeError):
            Control(Library(), logger=42)  # type: ignore

    def test_logger_exception(self, monkeypatch):
        """
        Test that exceptions raised by loggers do not propagate.
        """

        class FailingLogger(Logger):
            """
            Logger failing in check and log.
            """

            def check(self, message_type: MessageType) -> bool:
                if message_type == MessageType.AtomUndefined:
                    raise ValueError("check")
                return True

            def log(self, message_type: MessageType, message: str) -> None:
                raise ValueError("log")

        errors: list[str] = []
        monkeypatch.setattr(
            sys, "unraisablehook", lambda arg: errors.append(str(arg.exc_value))
        )
        ctl = Control(Library(), logger=FailingLogger())
        ctl.parse_string("p(1/0). q :- r.")
        assert ctl.ground() == GroundResult.Ok
        assert sorted(errors) == ["check", "log"]

    def test_logger_cycle(self):
        """
        Test that cycles through loggers are collected.
        """

        class CycleLogger(Logger):
            """
            Logger referencing an object that owns it.
            """

            owner: object = None

            def log(self, message_type: MessageType, message: str) -> None:
                pass

        lib = Library()
        for make in (
            lambda logger: Control(lib, logger=logger),
            lambda logger: ast.Program(lib, logger),
            lambda logger: ast.RewriteContext(lib, logger),
        ):
            logger = CycleLogger()
            logger.owner = make(logger)
            ref = weakref.ref(logger)
            del logger
            gc.collect()
            assert ref() is None

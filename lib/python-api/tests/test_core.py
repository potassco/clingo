"""
Unit tests for clingo.core module.
"""

import gc
import sys
import weakref

import pytest
from clingo import ast
from clingo.control import Control
from clingo.core import (
    Library,
    Location,
    Logger,
    Message,
    MessageCode,
    Note,
    Position,
    version,
)
from clingo.ground import GroundResult
from clingo.symbol import Function, Number, Symbol, parse_term
from util import needs_cpython_gc, needs_threads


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

    def test_logger_output(self):
        """
        Test that reported messages are passed to the output function.
        """
        msgs: list[tuple[MessageCode, str, str | None]] = []
        logger = Logger(
            lambda m: msgs.append(
                (m.code, m.text, str(m.location) if m.location is not None else None)
            )
        )
        assert logger.limit == 25
        lib = Library()
        ctl = Control(lib, logger=logger)
        ctl.parse_string("p(1/0). q :- r.")
        ctl.ground()
        # the text includes neither the location nor the message type
        assert msgs == [
            (
                MessageCode.OperationUndefined,
                "operation undefined:\n  1/0\n",
                "<string>:1:3-6",
            ),
            (
                MessageCode.AtomUndefined,
                "undefined predicate r/0",
                "<string>:1:14-15",
            ),
        ]
        # the control object exposes the logger it was given
        assert ctl.logger is logger
        ctl.logger.log(MessageCode.Warn, "custom")
        assert msgs[-1] == (MessageCode.Warn, "custom", None)
        pos = Position(lib, "f.lp", 2, 1)
        logger.print(MessageCode.Debug, "printed", Location(pos, pos))
        assert msgs[-1] == (MessageCode.Debug, "printed", "f.lp:2:1-1")
        with pytest.raises(TypeError):
            logger.print(MessageCode.Debug, "printed", pos)  # type: ignore

    def test_logger_notes(self):
        """
        Test that notes are passed to the output function with their message.
        """
        msgs: list[tuple[str, list[tuple[str, str | None]]]] = []

        def output(msg: Message) -> None:
            assert all(isinstance(note, Note) for note in msg.notes)
            msgs.append(
                (
                    msg.text,
                    [
                        (n.text, str(n.location) if n.location is not None else None)
                        for n in msg.notes
                    ],
                )
            )

        lib = Library()
        logger = Logger(output)
        ctl = Control(lib, logger=logger)
        ctl.parse_string("#const a=1.\n#const a=2.")
        with pytest.raises(RuntimeError):
            ctl.ground()
        assert msgs == [
            (
                "redefinition of constant:\n  #const a=2. [default]",
                [("previous definition:\n  #const a=1. [default]", "<string>:1:1-12")],
            )
        ]
        msgs.clear()
        pos = Position(lib, "f.lp", 2, 1)
        logger.print(
            MessageCode.Warn, "x", notes=[("a", Location(pos, pos)), ("b", None)]
        )
        logger.log(MessageCode.Warn, "y", None, (Note("c"),))
        assert msgs == [("x", [("a", "f.lp:2:1-1"), ("b", None)]), ("y", [("c", None)])]
        # received messages can be forwarded as they are
        forward = Logger(lambda msg: logger.print(*msg))
        forward.log(MessageCode.Warn, "z", Location(pos, pos), [Note("d", None)])
        assert msgs[-1] == ("z", [("d", None)])
        msg = Message(MessageCode.Warn, "w")
        assert msg.location is None and msg.notes == ()
        logger.print(*msg)
        assert msgs[-1] == ("w", [])
        for notes in ([("a",)], [("a", None, None)], [(1, None)], [("a", pos)], 42):
            with pytest.raises(TypeError):
                logger.print(MessageCode.Warn, "x", notes=notes)  # type: ignore
        assert len(msgs) == 4

    def test_logger_filter(self):
        """
        Test that disabled messages and the limit drop messages.
        """
        msgs: list[MessageCode] = []
        logger = Logger(lambda m: msgs.append(m.code), limit=1)
        logger.enable(MessageCode.OperationUndefined, False)
        assert not logger.enabled(MessageCode.OperationUndefined)
        assert not logger.enabled(MessageCode.Debug)
        ctl = Control(Library(), logger=logger)
        ctl.parse_string("p(1/0). q :- r. s :- t.")
        ctl.ground()
        assert msgs == [MessageCode.AtomUndefined]
        assert not logger.check(MessageCode.Warn)
        # errors are always reported
        logger.log(MessageCode.Error, "error")
        assert msgs[-1] == MessageCode.Error
        # setting the limit resets the count
        logger.limit = 0
        assert logger.check(MessageCode.Warn)
        logger.enable(MessageCode.OperationUndefined)
        assert logger.enabled(MessageCode.OperationUndefined)
        # messages below the log level are dropped
        assert logger.level == MessageCode.Info
        logger.level = MessageCode.Warn
        assert logger.level == MessageCode.Warn
        assert not logger.check(MessageCode.AtomUndefined)
        assert logger.check(MessageCode.Warn)
        logger.level = MessageCode.Debug
        assert logger.enabled(MessageCode.Debug)
        with pytest.raises(TypeError):
            logger.level = 1  # type: ignore

    def test_logger_options(self):
        """
        Test that options configure the logger of the control object.
        """
        logger = Logger()
        Control(Library(), ["--info=no-atom-undefined", "--message-limit=3"], logger)
        assert logger.limit == 3
        assert not logger.enabled(MessageCode.AtomUndefined)
        assert logger.enabled(MessageCode.OperationUndefined)
        Control(Library(), ["--log-level=warn"], logger)
        assert logger.level == MessageCode.Warn
        # failing options leave the logger untouched
        logger = Logger()
        for opts in (
            ["--message-limit=3", "--info=none", "--log-level=error", "--bogus"],
            ["--message-limit=-1"],
        ):
            with pytest.raises(RuntimeError):
                Control(Library(), opts, logger)
            assert logger.limit == 25
            assert logger.level == MessageCode.Info
            assert logger.enabled(MessageCode.AtomUndefined)

    def test_logger_shared(self):
        """
        Test that objects passed the same logger share its limit.
        """
        msgs: list[MessageCode] = []
        lib = Library()
        logger = Logger(lambda m: msgs.append(m.code), limit=2)
        for _ in range(2):
            ctl = Control(lib, logger=logger)
            ctl.parse_string("p(1/0). q(2/0).")
            ctl.ground()
        assert msgs == [MessageCode.OperationUndefined] * 2
        # the logger of a control object can be passed on
        ast.Program(lib, ctl.logger)
        with pytest.raises(RuntimeError):
            parse_term(lib, "f(", ctl.logger)
        assert msgs[-1] == MessageCode.Error

    def test_logger_error(self):
        """
        Test that the parse functions report errors via the logger.
        """
        lib = Library()
        msgs: list[MessageCode] = []
        logger = Logger(lambda m: msgs.append(m.code))
        with pytest.raises(RuntimeError):
            parse_term(lib, "f(", logger)
        with pytest.raises(RuntimeError):
            ast.parse_string(lib, "a :- (.", lambda stm: None, logger=logger)
        assert msgs == [MessageCode.Error] * 2

    def test_logger_default(self):
        """
        Test the default logger and argument checks.
        """
        ctl = Control(Library(), ["--message-limit=7"])
        assert ctl.logger is ctl.logger
        assert ctl.logger.limit == 7
        assert Logger().limit == 25
        assert Logger(limit=0).limit == 0
        with pytest.raises(TypeError):
            Control(Library(), logger=42)  # type: ignore
        with pytest.raises(TypeError):
            Logger(42)  # type: ignore
        with pytest.raises(TypeError):
            Logger().check(2)  # type: ignore
        with pytest.raises(OverflowError):
            Logger(limit=-1)

    def test_logger_exception(self, monkeypatch):
        """
        Test that exceptions raised by the output function do not propagate.
        """

        def output(msg: Message) -> None:
            raise ValueError(msg.code.name)

        errors: list[str] = []
        monkeypatch.setattr(
            sys, "unraisablehook", lambda arg: errors.append(str(arg.exc_value))
        )
        ctl = Control(Library(), logger=Logger(output))
        ctl.parse_string("p(1/0). q :- r.")
        assert ctl.ground() == GroundResult.Ok
        assert sorted(errors) == ["AtomUndefined", "OperationUndefined"]

    @needs_threads
    def test_logger_threads(self):
        """
        Test that the search thread can report messages while Python waits.
        """
        msgs: list[str] = []
        logger = Logger(lambda m: msgs.append(m.text), limit=0)
        ctl = Control(Library(), ["0"], logger)
        ctl.parse_string("{ a; b }.")
        ctl.ground()

        def on_model(model) -> None:
            ctl.logger.log(MessageCode.Warn, str(len(model.symbols(shown=True))))

        with ctl.start_solve(on_model=on_model, async_=True) as hnd:
            assert hnd.get().satisfiable
        assert sorted(msgs) == ["0", "1", "1", "2"]

    def test_logger_lifetime(self):
        """
        Test that objects keep the logger passed to them alive.
        """
        msgs: list[MessageCode] = []
        lib = Library()
        ctl = Control(lib, logger=Logger(lambda m: msgs.append(m.code)))
        gc.collect()
        ctl.parse_string("q :- r.")
        ctl.ground()
        assert msgs == [MessageCode.AtomUndefined]

    @needs_cpython_gc
    def test_logger_cycle(self):
        """
        Test that cycles through loggers are collected.
        """

        class Output:
            """
            Output function referencing an object that uses its logger.
            """

            owner: object = None

            def __call__(self, msg: Message) -> None:
                pass

        lib = Library()
        for make in (
            lambda logger: Control(lib, logger=logger),
            lambda logger: ast.Program(lib, logger),
            lambda logger: ast.RewriteContext(lib, logger),
            lambda logger: logger,
        ):
            output = Output()
            output.owner = make(Logger(output))
            ref = weakref.ref(output)
            del output
            gc.collect()
            assert ref() is None

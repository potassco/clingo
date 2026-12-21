"""
Unit tests for clingo.control module.
"""

import subprocess
import sys
from collections.abc import Mapping
from textwrap import dedent

import pytest
from clingo import ast
from clingo.control import Control
from clingo.core import Library
from clingo.ground import GroundResult
from clingo.symbol import Function, Number
from util import MCB, function_logger, needs_processes, needs_threads


class Context:
    """
    Simple test context.
    """

    def __init__(self, lib):
        """
        Initialize the context.
        """
        self._lib = lib

    def fun(self, arg):
        """
        Test function f.
        """
        return [arg, Number(self._lib, arg.number + 1)]

    def gun(self, arg):
        """
        Test function g.
        """
        return Number(self._lib, arg.number + 1)


class TestControl:
    # pylint: disable=attribute-defined-outside-init
    """
    Tests for the control module.
    """

    def setup_method(self, method):
        """
        Create lib.
        """
        assert method is not None
        self._lib = Library()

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

    def test_const_map(self):
        """
        Test the mapping protocol of the constant map.
        """
        ctl = Control(self.lib)
        ctl.parse_string("#const n=1. #const m=f(x).")
        ctl.ground()
        consts = ctl.const_map
        num = Number(self.lib, 1)
        fun = Function(self.lib, "f", [Function(self.lib, "x")])
        assert isinstance(consts, Mapping)
        assert consts.keys() >= {"n", "m"}
        assert ("n", num) in consts.items()
        assert ("n", fun) not in consts.items()
        assert fun in consts.values()
        assert 1 not in consts
        assert consts == dict(consts)
        with pytest.raises(TypeError):
            hash(consts)
        match consts:
            case {"n": n, "m": m}:
                assert n == num and m == fun
            case _:
                pytest.fail("mapping pattern did not match")

    @needs_threads
    def test_start_ground(self):
        """
        Test start_ground method with event handler and interruption.
        """
        ctl = Control(self.lib, ["--convert=text"])
        ctl.parse_string("#show.")
        ctl.parse_string("p(@fun(1)).")
        fres = None

        def f(res):
            nonlocal fres
            fres = res

        with ctl.start_ground(context=Context(self.lib), on_finish=f) as hnd:
            res = hnd.get()
        assert res == fres
        assert res == GroundResult.Ok
        assert ctl.buffer == dedent("""\
            p(1).
            p(2).
            #show.
            """)

    @needs_threads
    def test_open_ground_handle(self):
        """
        Test that an open ground handle has to be closed before the next call.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{ a }. #program p. b.")
        hnd = ctl.start_ground()
        assert hnd.get() == GroundResult.Ok
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.solve()
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.ground([("p", [])])
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.parse_string("c.")
        prg = ast.Program(self.lib)
        prg.add(ast.parse_statement(self.lib, "c."))
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.join(prg)
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.parts = [("p", [])]
        with pytest.raises(RuntimeError, match="handle is open"):
            _ = ctl.const_map
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.buffer = ""
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.main()
        hnd.close()
        ctl.ground([("p", [])])
        models: list[str] = []
        assert ctl.solve(on_model=lambda m: models.append(str(m))).satisfiable
        assert sorted(models) == ["a, b", "b"]

    @needs_threads
    def test_open_ground_handle_convert(self):
        """
        Test that an open ground handle also blocks parsing when converting.
        """
        ctl = Control(self.lib, ["--convert=text"])
        ctl.parse_string("a.")
        with ctl.start_ground() as hnd:
            assert hnd.get() == GroundResult.Ok
            with pytest.raises(RuntimeError, match="handle is open"):
                ctl.parse_string("b.")
            with pytest.raises(RuntimeError, match="handle is open"):
                ctl.buffer = ""
        ctl.parse_string("b.")
        assert ctl.ground() == GroundResult.Ok
        facts = [
            line for line in ctl.buffer.splitlines() if not line.startswith("#show")
        ]
        assert facts == ["a.", "b."]

    @needs_threads
    def test_start_ground_interrupt(self):
        """
        Test start_ground method with interruption.
        """
        ctl = Control(self.lib, ["--convert=text"])
        ctl.parse_string("#show.")
        ctl.parse_string("p(0).")
        ctl.parse_string("p(X+1) :- p(X).")
        with ctl.start_ground() as hnd:
            assert not hnd.wait(0.1)
            hnd.cancel()
            res = hnd.get()
        assert res == GroundResult.Interrupted
        # the partially grounded program can neither be grounded nor solved
        with pytest.raises(RuntimeError, match="interrupted"):
            ctl.ground()
        with pytest.raises(RuntimeError, match="interrupted"):
            ctl.solve()

    def test_ground_unsat(self):
        """
        Test that grounding reports unsatisfiable programs.
        """
        ctl = Control(self.lib)
        ctl.parse_string("a. #program p. :- a.")
        assert ctl.ground() == GroundResult.Ok
        assert ctl.ground([("p", [])]) == GroundResult.Unsatisfiable
        assert ctl.ground() == GroundResult.Unsatisfiable
        assert ctl.solve().unsatisfiable

    @needs_threads
    def test_start_ground_interrupt_nowait(self):
        """
        Test start_ground method with interruption without waiting.
        """
        ctl = Control(self.lib, ["--convert=text"])
        ctl.parse_string("#show.")
        ctl.parse_string("p(0).")
        ctl.parse_string("p(X+1) :- p(X).")
        with ctl.start_ground() as hnd:
            assert not hnd.wait(0.1)
            hnd.interrupt()
            res = hnd.get()
            hnd.interrupt()
        assert res == GroundResult.Interrupted

    @needs_processes
    def test_exit_cycle(self):
        """
        Test that objects in reference cycles can be collected at shutdown.
        """
        # the lambda's globals form a cycle with the handle owning the control
        code = dedent("""\
            from clingo.control import Control
            from clingo.core import Library
            ctl = Control(Library())
            ctl.parse_string("a.")
            ctl.ground()
            with ctl.start_solve(on_finish=lambda _: None) as hnd:
                hnd.get()
            """)
        res = subprocess.run(
            [sys.executable, "-c", code], capture_output=True, text=True, check=False
        )
        assert res.returncode == 0, res.stderr

    @needs_processes
    @needs_threads
    def test_exit_while_solving(self):
        """
        Test exiting while solver threads call into Python.
        """
        # the main thread exits while a daemon thread solves and solver threads
        # call the propagator and the logger
        code = dedent("""\
            import threading, time
            from clingo.control import Control
            from clingo.core import Library, Logger, MessageCode
            from clingo.propagate import Propagator
            logger = Logger(lambda msg: None, limit=0)
            class Prop(Propagator):
                def check(self, *args):
                    logger.log(MessageCode.Warn, "x")
            def work():
                ctl = Control(Library(), ["-t4", "0"], logger=logger)
                ctl.register_propagator(Prop())
                ctl.parse_string("{a(1..24)}.")
                ctl.ground()
                ctl.solve()
            threading.Thread(target=work, daemon=True).start()
            time.sleep(0.1)
            """)
        for _ in range(3):
            res = subprocess.run(
                [sys.executable, "-c", code],
                capture_output=True,
                text=True,
                check=False,
                timeout=60,
            )
            assert res.returncode == 0, res.stderr

    @needs_threads
    def test_start_ground_finish_error(self, monkeypatch):
        """
        Test that errors in the finish callback are reported as unraisable.
        """
        errors = []
        monkeypatch.setattr(
            sys, "unraisablehook", lambda arg: errors.append(arg.exc_value)
        )

        def on_finish(_):
            raise RuntimeError("on_finish")

        ctl = Control(self.lib)
        ctl.parse_string("a.")
        with ctl.start_ground(on_finish=on_finish) as hnd:
            assert hnd.get() == GroundResult.Ok
        assert [str(e) for e in errors] == ["on_finish"]

    def test_ground(self):
        """
        Test grounding.
        """
        ctl = Control(self.lib, ["--convert=text"])

        ctl.parse_string("a.")
        assert ctl.ground([("base", [])]) == GroundResult.Ok
        ctl.parse_string("#program acid(k). b(k).")
        ctl.ground([("acid", [Number(self.lib, i)]) for i in range(5)])

        prg = ast.Program(self.lib)
        prg.add(ast.parse_statement(self.lib, "#program parse."))
        prg.add(ast.parse_statement(self.lib, "c :- a."))
        ctl.join(prg)
        ctl.ground([("parse", [])])

        assert ctl.buffer == dedent("""\
            a.
            #show a/0.
            #show.
            b(0).
            b(1).
            b(2).
            b(3).
            b(4).
            #show b/1.
            c.
            #show c/0.
            """)

    def test_ground_context(self):
        """
        Test the grounding context.
        """

        ctl = Control(self.lib, ["--convert=text"])

        ctl.parse_string("p(@fun(1)).")
        ctl.parse_string("q(@gun(2)).")
        ctl.parse_string("#show.")
        ctl.ground([("base", [])], context=Context(self.lib))

        assert ctl.buffer == dedent("""\
            p(1).
            p(2).
            q(3).
            #show.
            """)

    def test_ground_context_missing(self):
        """
        Test that functions missing in the grounding context are undefined.
        """

        msgs = []
        lib = Library()
        ctl = Control(
            lib, ["--convert=text"], function_logger(lambda code, msg: msgs.append(msg))
        )

        ctl.parse_string("p(@fun(1)). q(@hun(2)). #show.")
        ctl.ground([("base", [])], context=Context(lib))

        assert ctl.buffer == dedent("""\
            p(1).
            p(2).
            #show.
            """)
        assert msgs == ["<string>:1:15-22: info: function not found `@hun/1`"]

    def test_include_errors(self, tmp_path):
        """
        Test that include errors are reported at the include directive.
        """
        msgs = []
        lib = Library()
        ctl = Control(lib, logger=function_logger(lambda code, msg: msgs.append(msg)))
        (tmp_path / "dir").mkdir()

        def quote(path):
            # NOTE: backslashes in Windows paths start escape sequences in strings
            return '"' + str(path).replace("\\", "\\\\").replace('"', '\\"') + '"'

        missing = quote(tmp_path / "missing.lp")
        directory = quote(tmp_path / "dir")
        with pytest.raises(RuntimeError):
            ctl.parse_string(f"#include {missing}.\n#include {directory}.")
        assert len(msgs) == 2
        assert msgs[0].startswith("<string>:1:1-")
        assert "error: file not found:" in msgs[0]
        assert msgs[1].startswith("<string>:2:1-")
        assert "error: cannot include directory:" in msgs[1]

    def test_unicode_paths(self, tmp_path):
        """
        Test that file names are UTF-8 encoded, which they are not by default on Windows.
        """
        msgs = []
        lib = Library()
        ctl = Control(lib, logger=function_logger(lambda code, msg: msgs.append(msg)))
        folder = tmp_path / "dïr"
        folder.mkdir()
        (folder / "ünï.lp").write_text('a. #include "bär.lp".', encoding="utf-8")
        (folder / "bär.lp").write_text("b :- a.", encoding="utf-8")
        (folder / "fëhler.lp").write_text("x(", encoding="utf-8")
        ctl.parse_files([str(folder / "ünï.lp")])
        ctl.ground()
        assert sorted(
            str(atom.symbol) for base in ctl.base.values() for atom in base.values()
        ) == ["a", "b"]

        target = tmp_path / "äußer.aspif"
        ctl.write_aspif(str(target))
        assert target.read_text(encoding="utf-8").startswith("asp ")

        missing = folder / "fëhlt.lp"
        with pytest.raises(RuntimeError):
            ctl.parse_files([str(missing), str(folder / "fëhler.lp")])
        assert len(msgs) == 2
        assert msgs[0].endswith(f"file not found: {missing}")
        assert "fëhler.lp:" in msgs[1]

    def test_join(self):
        """
        Test adding a single parsed statement to a program.
        """
        ctl = Control(self.lib, [])
        ctl.parse_string("a.")

        prg = ast.Program(self.lib)
        prg.add(ast.parse_statement(self.lib, "b :- a."))
        ctl.join(prg)

        ctl.ground([("base", [])])

        mcb = MCB()
        assert ctl.solve(on_model=mcb).satisfiable
        assert mcb.symbols == [["a", "b"]]

    def test_incmode(self):
        """
        Test running the incremental mode from python.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string(dedent("""\
                #include <incmode>.

                #program base.

                {a;b;c}.

                #program step(k).

                { c(k) }.
                q(k) :- c(k).

                #program check(k).

                :- not c(3), query(k).
                """))
        # NOTE: we cannot intercept models here; the incmode is more
        # interesting for clingo-based apps.
        ctl.main()
        mcb = MCB()
        ctl.solve(on_model=mcb)
        assert all("c(3)" in mdl for mdl in mcb.symbols)
        assert len(mcb.symbols) == 32

    def test_assume(self):
        """
        Test passing assumptions to the solver.
        """
        ctl = Control(self.lib)
        ctl.parse_string("a.")
        ctl.main()
        res = ctl.solve(assumptions=[(Function(self.lib, "a"), True)])
        assert res.satisfiable
        res = ctl.solve(assumptions=[(Function(self.lib, "a"), False)])
        assert res.unsatisfiable
        res = ctl.solve(assumptions=[(Function(self.lib, "b"), True)])
        assert res.unsatisfiable
        res = ctl.solve(assumptions=[(Function(self.lib, "b"), False)])
        assert res.satisfiable

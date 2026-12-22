"""
Unit tests for clingo.solve module.
"""

import gc
import sys
import threading
import time

import pytest
from clingo.control import Control
from clingo.core import Library
from clingo.propagate import Propagator
from clingo.solve import Model, ModelType
from clingo.symbol import Function, Symbol
from util import MCB, needs_cpython_gc, needs_threads


class TestSolve:
    # pylint: disable=attribute-defined-outside-init
    """
    Tests for the solve module.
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

    def test_solve(self):
        """
        Test solving.
        """
        res = [["a"], ["b"]]
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("1 { a; b } 1.")
        ctl.ground()

        # default
        mcb = MCB()
        ofr = []
        assert ctl.solve(on_model=mcb, on_finish=ofr.append).satisfiable
        assert mcb.symbols == res
        assert len(ofr) == 1
        assert ofr[0].satisfiable

        # yield
        mcb = MCB()
        mcc = MCB()
        with ctl.start_solve(on_model=mcb, yield_=True) as hnd:
            for mdl in hnd:
                mcc(mdl)
            assert hnd.get().satisfiable
        assert mcb.symbols == res
        assert mcc.symbols == res

    @needs_threads
    def test_solve_async(self):
        """
        Test asynchronous solving.
        """
        res = [["a"], ["b"]]
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("1 { a; b } 1.")
        ctl.ground()

        # async
        mcb = MCB()
        with ctl.start_solve(on_model=mcb, async_=True) as hnd:
            assert hnd.get().satisfiable
        assert mcb.symbols == res

        # yield+async
        mcb = MCB()
        mcc = MCB()
        with ctl.start_solve(on_model=mcb, yield_=True, async_=True) as hnd:
            while mdl := hnd.model():
                mcc(mdl)
                hnd.resume()
            assert hnd.get().satisfiable
        assert mcb.symbols == res
        assert mcc.symbols == res

    def test_finish_error(self, monkeypatch):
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
        ctl.ground()
        assert ctl.solve(on_finish=on_finish).satisfiable
        assert [str(e) for e in errors] == ["on_finish"]

    @needs_threads
    def test_interrupt(self):
        """
        Test interrupting a search without waiting for it.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{ a(1..64) }.")
        ctl.ground()

        # interrupt while a model is held
        with ctl.start_solve(yield_=True, async_=True) as hnd:
            assert hnd.model() is not None
            hnd.interrupt()
            assert hnd.get().interrupted

        # interrupt while a model is reported but not yet retrieved
        done = threading.Event()
        with ctl.start_solve(
            yield_=True, async_=True, on_finish=lambda _: done.set()
        ) as hnd:
            time.sleep(0.1)
            hnd.interrupt()
            assert done.wait(2)

        # interrupt a running search
        with ctl.start_solve(on_model=lambda _: None, async_=True) as hnd:
            assert not hnd.wait(0.01)
            hnd.interrupt()
            assert hnd.get().interrupted

    def test_core(self):
        """
        Test solving.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{a; b; c}. :- a, b.")
        ctl.ground()

        def lit(name: str) -> tuple[Symbol, bool] | int:
            fun = Function(self.lib, name, [])
            return ctl.base[(name, 0)][fun].literal

        assumptions = [lit("a"), lit("b"), lit("c")]

        with ctl.start_solve(assumptions=assumptions) as hnd:
            assert hnd.get().unsatisfiable
            assert sorted(hnd.core()) == sorted(assumptions[:2])

    def test_control(self):
        """
        Test control.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("a. 1 {b; c; d} 1.")
        ctl.ground()

        def lit(name: str) -> Symbol:
            return Function(self.lib, name, [])

        atoms = [lit("b"), lit("c"), lit("d")]
        a = next(iter(ctl.base[("a", 0)].values())).literal
        i = 0

        with ctl.start_solve(yield_=True) as hnd:
            for mdl in hnd:
                i += 1
                assert mdl.type == ModelType.StableModel
                assert mdl.number == i
                assert mdl.thread_id == 0
                assert mdl.contains(lit("a"))
                assert mdl.is_true(a)
                if len(atoms) == 3:
                    syms = [
                        atom.symbol
                        for base in mdl.control.base.values()
                        for atom in base.values()
                    ]
                    assert sorted(syms) == sorted(atoms + [lit("a")])
                    atoms = [atom for atom in atoms if not mdl.contains(atom)]
                    mdl.control.add_clause([(atoms.pop(), False)])
                else:
                    assert len(atoms) == 1
                    assert mdl.contains(atoms[0])
            assert hnd.get().satisfiable

    def test_optimize(self):
        """
        Test optimization.
        """
        ctl = Control(self.lib, [])
        ctl.parse_string("1 {a; b} 1. #minimize { 1:a; 2: b }.")
        ctl.ground()

        with ctl.start_solve(yield_=True) as hnd:
            for mdl in hnd:
                assert mdl.priorities == [0]
                assert not mdl.optimality_proven
            assert hnd.get().satisfiable
            last = hnd.last()
            assert last
            assert last.optimality_proven
            assert last.cost == [1]
            assert last.priorities == [0]

    def test_unsat(self):
        """
        Test lower bounds reported during optimization.
        """
        ctl = Control(self.lib, ["--opt-str=usc,oll,0", "--stats=2"])
        ctl.parse_string(
            "1 { p(X); q(X) } 1 :- X=1..3. #minimize { 1,p,X: p(X); 1,q,X: q(X) }.",
        )
        ctl.ground()
        lower = []
        assert ctl.solve(on_unsat=lower.append).satisfiable
        assert ctl.stats["summary"]["lower"].nestify() == [3.0]
        assert lower == [[1], [2], [3]]

    def test_consequence(self):
        """
        Test enumeration of consequences.
        """
        ctl = Control(self.lib, ["--enum-mode=brave"])
        ctl.parse_string("a. 1 {b; c} 1. {d}. :- d, b. :- d, c.")
        ctl.ground()

        def lit(name: str) -> int:
            return next(iter(ctl.base[(name, 0)].values())).literal

        with ctl.start_solve(yield_=True) as hnd:
            it = iter(hnd)
            mdl = next(it)
            n1, n2 = "b", "c"
            if mdl.is_true(lit("c")):
                n2, n1 = n1, n2
            assert mdl.type == ModelType.BraveConsequences
            assert mdl.is_consequence(lit("a"))
            assert mdl.is_consequence(lit(n1))
            assert mdl.is_consequence(lit(n2)) is None
            assert mdl.is_consequence(lit("d")) is None
            mdl = next(it)
            assert mdl.type == ModelType.BraveConsequences
            assert mdl.is_consequence(lit("a"))
            assert mdl.is_consequence(lit(n1)) is True
            assert mdl.is_consequence(lit(n2)) is True
            assert mdl.is_consequence(lit("d")) is None
            try:
                next(it)
            except StopIteration:
                pass
            assert hnd.get().satisfiable
            last = hnd.last()
            assert last
            assert last.type == ModelType.BraveConsequences
            assert last.is_consequence(lit("a"))
            assert last.is_consequence(lit("b"))
            assert last.is_consequence(lit("c"))
            assert last.is_consequence(lit("d")) is False

    def test_extend(self):
        """
        Test extending models.
        """

        ctl = Control(self.lib, [])
        ctl.ground()
        ctl.parse_string("a.")
        ctl.ground()

        def sym(name: str) -> Symbol:
            return Function(self.lib, name, [])

        def extend(mdl: Model):
            mdl.extend([sym("b"), sym("c")])

        with ctl.start_solve(on_model=extend) as hnd:
            assert hnd.get().satisfiable
            last = hnd.last()
            assert last
            assert last.symbols(theory=True) == [sym("b"), sym("c")]
            assert last.symbols(shown=True) == [sym("a"), sym("b"), sym("c")]

    def test_cautious_consequences(self):
        """
        Test is_consequence function of model.
        """

        def lookup(m: Model, name: str):
            return m.control.base[Function(self.lib, name)].literal

        def on_model(m: Model):
            a = lookup(m, "a")
            b = lookup(m, "b")
            c = lookup(m, "c")
            ca = m.is_consequence(a)
            cb = m.is_consequence(b)
            cc = m.is_consequence(c)
            nca = m.is_consequence(-a)
            ncb = m.is_consequence(-b)
            ncc = m.is_consequence(-c)
            assert ca is True
            assert nca is False
            assert ncb is False
            assert ncc is False
            if m.number == 1:
                assert ncb is None or ncb is False
                assert ncc is None or ncc is False
                assert cb is None or cb is False
                assert cc is None or cc is False
                assert cb != cc
            if m.number == 2:
                assert cb is False
                assert cc is False

        ctl = Control(self.lib, [])
        ctl.config.solve.enum_mode = "cautious"
        ctl.parse_string("a. b | c.")
        ctl.ground([("base", [])])
        assert ctl.solve(on_model=on_model).satisfiable

    def test_open_handle(self):
        """
        Test that an open solve handle has to be closed before the next call.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{ a }. #program p. b.")
        ctl.ground()
        hnd = ctl.start_solve()
        assert hnd.get().satisfiable
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.ground([("p", [])])
        with pytest.raises(RuntimeError, match="handle is open"):
            ctl.solve()
        hnd.close()
        ctl.ground([("p", [])])
        models: list[str] = []
        assert ctl.solve(on_model=lambda m: models.append(str(m))).satisfiable
        assert sorted(models) == ["a, b", "b"]

    def test_single_shot(self):
        """
        Test that a single-shot program can be inspected but not changed after solving.
        """
        ctl = Control(self.lib, ["0", "--single-shot"])
        ctl.parse_string("a. { b }. #show a/0. #show b/0. #show 7 : b. #program p. c.")
        ctl.ground()
        lit_a = ctl.base.get(Function(self.lib, "a")).literal
        lit_b = ctl.base.get(Function(self.lib, "b")).literal
        models: list[tuple[str, bool]] = []

        def on_model(m: Model) -> None:
            models.append((str(m), m.is_true(lit_b)))
            m.control.add_clause([lit_b])

        assert ctl.solve(on_model=on_model).satisfiable
        assert models == [("a", False), ("a, b, 7", True)]
        assert ctl.base.is_fact(lit_a)
        calls = [
            lambda: ctl.solve(),
            lambda: ctl.ground([("p", [])]),
            lambda: ctl.start_ground([("p", [])]),
            lambda: ctl.parse_string("d."),
            lambda: ctl.backend.__enter__(),
            lambda: ctl.register_propagator(Propagator()),
        ]
        for call in calls:
            with pytest.raises(RuntimeError, match="single-shot program after solving"):
                call()

    @pytest.mark.parametrize("async_", [False, pytest.param(True, marks=needs_threads)])
    def test_handle_cycle(self, async_: bool):
        """
        Test that a handle in a garbage cycle with its control is closed first.
        """
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{ a; b; c }.")

        class Keep(Propagator):
            """
            Propagator keeping a reference to the handle.
            """

            hnd: object = None

        prop = Keep()
        ctl.register_propagator(prop)
        ctl.ground()
        hnd = ctl.start_solve(yield_=True, async_=async_)
        assert hnd.model() is not None
        # the control references the propagator, which references the handle
        prop.hnd = hnd
        del hnd, ctl, prop
        gc.collect()

    @needs_cpython_gc
    @pytest.mark.parametrize("async_", [False, pytest.param(True, marks=needs_threads)])
    def test_handle_drop(self, async_: bool):
        """
        Test dropping a handle whose search calls callbacks when it is stopped.
        """
        kept: list[object] = []
        ctl = Control(self.lib, ["0"])
        ctl.parse_string("{ a; b; c }.")
        ctl.ground()
        hnd = ctl.start_solve(
            on_stats=lambda step, accu: kept.append(step), yield_=True, async_=async_
        )
        assert hnd.model() is not None
        del hnd
        assert len(kept) == 1
        kept.clear()
        assert ctl.solve().satisfiable

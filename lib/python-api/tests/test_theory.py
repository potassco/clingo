"""
Unit tests for the clingo.theory module.
"""

import ctypes
import gc
import os
from collections.abc import Callable, Sequence
from pathlib import Path
from typing import cast

import pytest
from clingo.app import AppOptions
from clingo.ast import Program, parse_string
from clingo.ast.statements import Statement
from clingo.control import Control
from clingo.core import Library
from clingo.script import Script
from clingo.script import register as register_script
from clingo.solve import Model, SolveHandle
from clingo.stats import Stats
from clingo.symbol import Function, Number, Symbol
from clingo.theory import Theory

CAPSULE_NAME_GOOD = b"clingo_theory_create"
CAPSULE_NAME_BAD = b"wrong_name"


def _load_fake_theory():
    """
    Load the fake theory plugin built by CMake.
    """
    path = os.environ.get("PYCLINGO_FAKE_THEORY")
    if path is None:
        path = "./build/debug/bin/python/fake_theory.so"
        if not os.path.exists(path):
            pytest.skip("the fake theory plugin is not available")
    return ctypes.CDLL(path)


def _capsule_new(ptr: int, name: bytes):
    """
    Create a Python capsule from a function pointer.
    """
    cap_new = ctypes.pythonapi.PyCapsule_New
    cap_new.restype = ctypes.py_object
    cap_new.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p]
    return cap_new(ctypes.c_void_p(ptr), name, None)


def _create_capsule(lib: ctypes.CDLL, name: bytes = CAPSULE_NAME_GOOD):
    """
    Build a theory-create capsule from fake_theory.
    """
    fn = lib.fake_theory_create
    ptr = ctypes.cast(fn, ctypes.c_void_p).value
    assert ptr is not None
    return _capsule_new(ptr, name)


def _counts(plugin: ctypes.CDLL) -> tuple[int, int, int, int]:
    """
    Get how often the theory was prepared, received models and statistics, and
    was destroyed.
    """
    values = [ctypes.c_uint() for _ in range(4)]
    plugin.fake_theory_counts(*(ctypes.byref(x) for x in values))
    prepared, models, stats, destroyed = (x.value for x in values)
    return prepared, models, stats, destroyed


class TestTheory:
    # pylint: disable=attribute-defined-outside-init
    """
    Tests for the theory module.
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

    def test_construct_invalid_capsule_name(self):
        """
        Theory constructor validates capsule name.
        """
        plugin = _load_fake_theory()
        cap = _create_capsule(plugin, CAPSULE_NAME_BAD)
        with pytest.raises(ValueError):
            Theory(self.lib, cap)

    def test_info_and_assignment(self):
        """
        Test info access and assignment API.
        """
        plugin = _load_fake_theory()
        cap = _create_capsule(plugin)
        theory = Theory(self.lib, cap)
        fun = Function(self.lib, "foo")
        large = Number(self.lib, 1234567890123456789012345678901234567890)

        assert theory.version == (1, 2, 3)
        assert theory.name == "fake-theory"
        assert theory.commit_hash == "deadbeef"
        assert theory.has_assignment

        assignment = theory.assignment(0)

        symbol = Number(self.lib, 10)
        assert assignment.get(symbol) == 0
        assert assignment.get(Number(self.lib, 999)) is None

        assert assignment[0] == assignment[symbol] == 7
        assert assignment[1] == pytest.approx(3.5)
        assert assignment[2] == fun

        with pytest.raises(IndexError):
            assignment[3]

        with pytest.raises(IndexError):
            assignment[Number(self.lib, 999)]

        values = list(assignment)
        assert len(values) == 3
        assert values[0] == (Number(self.lib, 10), 7)
        assert values[1][0] == Number(self.lib, 20)
        assert values[1][1] == pytest.approx(3.5)
        assert values[2][0] == large
        assert values[2][1] == fun

    def test_value(self):
        """
        Test value(thread_id, symbol).
        """
        plugin = _load_fake_theory()
        cap = _create_capsule(plugin)
        theory = Theory(self.lib, cap)
        fun = Function(self.lib, "foo")
        large = Number(self.lib, 1234567890123456789012345678901234567890)

        assert theory.value(0, Number(self.lib, 10)) == 7
        assert theory.value(0, Number(self.lib, 20)) == pytest.approx(3.5)
        assert theory.value(0, large) == fun
        assert theory.value(0, Number(self.lib, 999)) is None

    def test_api(self, tmp_path: Path):
        """
        Exercise all callable methods.
        """
        plugin = _load_fake_theory()
        cap = _create_capsule(plugin)
        theory = Theory(self.lib, cap)

        control = Control(self.lib)

        assert theory.register(control) is None
        with pytest.raises(TypeError):
            theory.register_options(cast(AppOptions, None))

        assert theory.validate_options() is None
        assert theory.prepare(control) is None

        statements = []
        parse_string(self.lib, "a.", statements.append)
        assert statements

        prg = Program(self.lib)
        for stm in statements:
            theory.rewrite(stm, prg.add)
        control.join(prg)

        with pytest.raises(TypeError):
            theory.rewrite(statements[0], cast(Callable[[Statement], None], None))

        assert theory.rewrite_string(self.lib, control, "b.") is None

        path_c = tmp_path / "rewrite_a.lp"
        path_d = tmp_path / "rewrite_b.lp"
        path_c.write_text("c.\n", encoding="utf-8")
        path_d.write_text("d.\n", encoding="utf-8")
        assert (
            theory.rewrite_files(self.lib, control, [str(path_c), str(path_d)]) is None
        )

        # the control has to belong to the library of the theory
        other = Library()
        with pytest.raises(ValueError, match="different library"):
            theory.register(Control(other))
        with pytest.raises(ValueError, match="different library"):
            theory.rewrite_string(other, control, "b.")

        control.parse_string("d.")
        control.ground([("base", [])])

        seen_model = False
        seen_stats = False

        def _on_model(model: Model) -> None:
            nonlocal seen_model
            seen_model = True
            assert sorted(model.symbols(shown=True)) == [
                Function(self.lib, "a"),
                Function(self.lib, "b"),
                Function(self.lib, "c"),
                Function(self.lib, "d"),
            ]
            assert theory.on_model(model) is None

        def _on_stats(step: Stats, accu: Stats) -> None:
            nonlocal seen_stats
            seen_stats = True
            assert theory.on_stats(step, accu) is None

        control.solve(on_model=_on_model, on_stats=_on_stats)
        assert seen_model
        assert seen_stats

    def _main_theory(self, search: bool = False) -> tuple[ctypes.CDLL, Theory]:
        """
        Create a theory and reset its counters.
        """
        plugin = _load_fake_theory()
        plugin.fake_theory_reset(ctypes.c_bool(search))
        return plugin, Theory(self.lib, _create_capsule(plugin))

    @pytest.mark.parametrize("threads", [1, 4])
    def test_main(self, threads: int):
        """
        Pass a theory to the main function of a control.
        """
        plugin, theory = self._main_theory()
        control = Control(self.lib, ["0", f"--parallel-mode={threads}"])
        theory.register(control)
        control.parse_string("{a; b; c}.")
        assert control.main(theory) is None
        assert _counts(plugin) == (1, 8, 1, 0)
        # the theory is only used while main is running
        control.solve()
        assert _counts(plugin) == (1, 8, 1, 0)

    def test_main_search(self):
        """
        Theories can replace the solve call of the default flow.
        """
        plugin, theory = self._main_theory(True)
        control = Control(self.lib, ["0"])
        control.parse_string("{a}.")
        control.main(theory=theory)
        assert _counts(plugin) == (2, 4, 2, 0)

    @pytest.mark.parametrize("method", ["register", "prepare", "main"])
    def test_keep(self, method: str):
        """
        Theories live as long as the controls using them.
        """
        plugin, theory = self._main_theory()
        control = Control(self.lib)
        getattr(control if method == "main" else theory, method)(
            theory if method == "main" else control
        )
        del theory
        gc.collect()
        assert _counts(plugin)[3] == 0
        del control
        gc.collect()
        assert _counts(plugin)[3] == 1

    def test_main_incmode(self):
        """
        Theories are also used in the incremental mode.
        """
        plugin, theory = self._main_theory(True)
        control = Control(self.lib, ["0"])
        control.parse_string(
            "#include <incmode>. #program check(t). :- query(t), t < 2."
        )
        control.main(theory)
        assert _counts(plugin) == (3, 1, 3, 0)

    @pytest.mark.parametrize("threads", [1, 4])
    def test_main_script(self, threads: int):
        """
        Solve calls of scripts pass models to the theory before the handler.
        """
        plugin, theory = self._main_theory()
        handle: SolveHandle | None = None

        class MainScript(Script):
            """
            Script with a main function solving multiple times.
            """

            def name(self) -> str:
                return "test"

            def version(self) -> str:
                return "1"

            def execute(self, code: str) -> None:
                pass

            def call(
                self, lib: Library, name: str, arguments: Sequence[Symbol]
            ) -> Sequence[Symbol]:
                return []

            def callable(self, name: str, arguments: int) -> bool:
                return name == "main" and arguments == 0

            def main(self, lib: Library, control: Control) -> None:
                nonlocal handle
                control.ground()
                models = []

                def on_model(model: Model) -> None:
                    models.append(model.symbols(theory=True))

                control.solve(on_model=on_model)
                assert models == [[Number(lib, 42)]] * 8
                assert _counts(plugin) == (1, 8, 1, 0)
                with control.start_solve(yield_=True) as hnd:
                    for model in hnd:
                        assert model.symbols(theory=True) == [Number(lib, 42)]
                assert _counts(plugin) == (2, 16, 2, 0)
                handle = control.start_solve(yield_=True, async_=True)

        register_script(self.lib, MainScript())
        control = Control(self.lib, ["0", f"--parallel-mode={threads}"])
        control.parse_string("{a; b; c}.")
        control.main(theory)

        # the theory is kept alive for the handle
        del theory
        gc.collect()
        assert _counts(plugin)[3] == 0
        assert handle is not None
        with handle:
            assert [m.symbols(theory=True) for m in handle] == [
                [Number(self.lib, 42)]
            ] * 8
        assert _counts(plugin) == (3, 24, 3, 0)
        handle = None
        del control
        gc.collect()
        assert _counts(plugin)[3] == 1

    def test_main_invalid(self):
        """
        The theory has to be valid and belong to the library of the control.
        """
        _, theory = self._main_theory()
        with pytest.raises(TypeError):
            Control(self.lib).main(cast(Theory, 1))
        with pytest.raises(ValueError, match="different library"):
            Control(Library()).main(theory)
        Control(self.lib).main(None)

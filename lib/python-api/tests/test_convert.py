"""
Unit tests for the --convert option.
"""

from textwrap import dedent

import pytest
from clingo.backend import ExternalType
from clingo.control import Control
from clingo.core import Library
from clingo.solve import Model
from clingo.symbol import Function


def param(value: str, arg_name="ctl") -> pytest.MarkDecorator:
    """
    Helper function to create parameterized tests for the convert option.
    """
    return pytest.mark.parametrize(arg_name, [value], indirect=True)


class TestConvert:
    """
    Tests for the --convert option.
    """

    @pytest.fixture
    def lib(self) -> Library:
        """
        Create library.
        """
        return Library()

    @pytest.fixture
    def ctl(self, lib: Library, request: pytest.FixtureRequest) -> Control:
        """
        Create control with convert option.
        """
        return Control(lib, [f"--convert={request.param}"])

    @param("smodels")
    def test_smodels(self, ctl: Control) -> None:
        """
        Test smodels conversion.
        """
        ctl.parse_string("1 {a; b} 1.")
        ctl.ground()
        ctl.solve()
        assert ctl.buffer == dedent("""\
            90 0
            1 2 0 0
            3 1 3 2 0 2 4
            3 1 5 2 0 2 4
            1 1 2 1 6 2
            2 7 2 0 1 8 9
            2 10 2 0 2 8 9
            1 6 2 1 10 7
            1 4 0 0
            1 8 2 0 4 3
            1 9 2 0 4 5
            0
            3 a
            5 b
            0
            B+
            0
            B-
            1
            0
            1
            """)

    @param("aspif")
    def test_aspif(self, ctl: Control) -> None:
        """
        Test aspif conversion.
        """
        ctl.parse_string("1 {a; b} 1.")
        ctl.ground()
        ctl.solve()
        assert ctl.buffer == dedent("""\
            asp 2 0 0 incremental
            1 0 1 1 0 0
            1 1 1 3 0 2 1 2
            1 1 1 4 0 2 1 2
            1 0 0 0 2 -7 1
            4 0 3 1 a
            4 0 4 1 b
            1 0 1 8 1 1 2 5 1 6 1
            1 0 1 9 1 2 2 5 1 6 1
            1 0 1 7 0 2 8 -9
            1 0 1 2 0 0
            1 0 1 5 0 2 2 3
            1 0 1 6 0 2 2 4
            0
            """)

    @param("aspif")
    def test_aspif_incremental_assume(self, ctl: Control) -> None:
        """
        Test that converting incremental aspif keeps only the assumptions of the last step.
        """
        ctl.parse_string(dedent("""\
                asp 1 0 0 incremental
                1 1 1 1 0 0
                4 1 a 1 1
                6 1 -1
                0
                6 1 1
                0
                """))
        ctl.ground()
        ctl.solve()
        assert ctl.buffer == dedent("""\
            asp 2 0 0 incremental
            1 1 1 1 0 0
            4 0 1 1 a
            6 1 1
            0
            """)

    @param("aspif")
    def test_aspif_term_ids(self, ctl: Control) -> None:
        """
        Test that fresh term ids do not collide with term ids read from aspif.
        """
        ctl.parse_string(dedent("""\
                asp 2 0 0
                1 1 1 1 0 0
                4 1 0 4 f(1)
                4 2 0 1 1
                0
                """))
        ctl.parse_string("{b}. #show g(2) : b.")
        ctl.ground()
        ctl.solve()
        assert "4 1 1 4 g(2)\n4 2 1 1 2\n" in ctl.buffer

    @param("aspif")
    def test_aspif_backend(self, lib: Library, ctl: Control) -> None:
        """
        Test that statements added via the backend are converted like grounded ones.
        """
        ctl.parse_string("a.")
        ctl.ground()
        with ctl.backend as backend:
            a = backend.atom(Function(lib, "a"))
            x = backend.atom(Function(lib, "x"))
            y = backend.atom()
            backend.rule([y], [a], choice=True)
            backend.weight_rule([x], 1, [(y, 1), (a, 1)])
            backend.minimize([(y, 2)], 1)
            backend.external(backend.atom(), ExternalType.Free)
        ctl.solve()
        assert ctl.buffer == dedent("""\
            asp 2 0 0 incremental
            1 0 1 1 0 0
            4 0 1 1 a
            1 1 1 3 0 1 1
            1 0 1 2 1 1 2 3 1 1 1
            2 1 1 3 2
            5 4 0
            4 0 2 1 x
            0
            """)

    @pytest.mark.parametrize(
        "ctl", ["text", "aspif", "smodels", "reify"], indirect=True
    )
    def test_base(self, lib: Library, ctl: Control) -> None:
        """
        Test that base queries know nothing about converted programs.
        """
        ctl.parse_string("a. #external e. #show e/0.")
        ctl.ground()
        for name in ["a", "e"]:
            atom = ctl.base.get(Function(lib, name))
            assert atom is not None
            lit = atom.literal
            assert not ctl.base.is_fact(lit)
            assert not ctl.base.is_external(lit)
            assert not ctl.base.is_shown(lit)
            assert not ctl.base.is_projected(lit)
            assert not ctl.base.is_current(lit)
        with pytest.raises(RuntimeError, match="not in solving mode"):
            ctl.write_aspif()

    @param("aspif")
    def test_aspif_backend_facts(self, lib: Library, ctl: Control) -> None:
        """
        Test that facts added via the backend are facts for the grounder.
        """
        ctl.parse_string("#program p. q :- a. r :- b. s :- c.")
        with ctl.backend as backend:
            a = backend.atom(Function(lib, "a"))
            b = backend.atom(Function(lib, "b"))
            c = backend.atom(Function(lib, "c"))
            backend.rule([a], [])
            backend.weight_rule([b], 0, [(a, 1)])
            backend.rule([c], [], choice=True)
        ctl.ground([("p", [])])
        ctl.solve()
        assert ctl.buffer == dedent("""\
            asp 2 0 0 incremental
            1 0 1 1 0 0
            1 0 1 2 0 0
            1 1 1 3 0 0
            4 0 1 1 a
            4 0 2 1 b
            4 0 3 1 c
            1 0 1 4 0 0
            1 0 1 5 0 1 3
            4 0 4 1 q
            4 0 4 1 r
            4 0 5 1 s
            0
            """)

    def test_aspif_single_shot(self, lib: Library) -> None:
        """
        Test that single-shot aspif conversion omits the incremental tag.
        """
        ctl = Control(lib, ["--convert=aspif", "--single-shot"])
        ctl.parse_string("a.")
        ctl.ground()
        ctl.solve()
        assert ctl.buffer.splitlines()[0] == "asp 2 0 0"

    @pytest.mark.parametrize("ctl", ["aspif", "smodels", "reify"], indirect=True)
    def test_empty_model(self, lib: Library, ctl: Control) -> None:
        """
        Test that converted programs have one empty model.
        """
        ctl.parse_string("a. {b}. #show a/0. #show b/0.")
        ctl.ground()
        lit = ctl.base.get(Function(lib, "a")).literal
        found: list[tuple[list[str], list[str], bool, bool, bool]] = []
        consequences: list[tuple[bool | None, bool | None]] = []

        def on_model(m: Model) -> None:
            found.append(
                (
                    [str(sym) for sym in m.symbols(shown=True)],
                    [str(sym) for sym in m.symbols(atoms=True)],
                    m.contains(Function(lib, "a")),
                    m.is_true(lit),
                    m.is_true(-lit),
                )
            )
            consequences.append((m.is_consequence(lit), m.is_consequence(-lit)))

        assert ctl.solve(on_model=on_model).satisfiable
        assert found == [([], [], False, False, True)]
        assert consequences == [(False, True)]

    @param("reify")
    def test_reify(self, ctl: Control) -> None:
        """
        Test reify conversion.
        """
        ctl.parse_string("1 {a; b} 1.")
        ctl.ground()
        ctl.solve()
        assert ctl.buffer == dedent("""\
            tag(incremental).
            atom_tuple(0).
            atom_tuple(0,1).
            literal_tuple(0).
            rule(disjunction(0),normal(0)).
            atom_tuple(1).
            atom_tuple(1,3).
            literal_tuple(1).
            literal_tuple(1,1).
            literal_tuple(1,2).
            rule(choice(1),normal(1)).
            atom_tuple(2).
            atom_tuple(2,4).
            rule(choice(2),normal(1)).
            atom_tuple(3).
            literal_tuple(2).
            literal_tuple(2,-7).
            literal_tuple(2,1).
            rule(disjunction(3),normal(2)).
            outputAtom(a,3).
            outputAtom(b,4).
            atom_tuple(4).
            atom_tuple(4,8).
            weighted_literal_tuple(0).
            weighted_literal_tuple(0,5,1).
            weighted_literal_tuple(0,6,1).
            rule(disjunction(4),sum(0,1)).
            atom_tuple(5).
            atom_tuple(5,9).
            rule(disjunction(5),sum(0,2)).
            atom_tuple(6).
            atom_tuple(6,7).
            literal_tuple(3).
            literal_tuple(3,-9).
            literal_tuple(3,8).
            rule(disjunction(6),normal(3)).
            atom_tuple(7).
            atom_tuple(7,2).
            rule(disjunction(7),normal(0)).
            atom_tuple(8).
            atom_tuple(8,5).
            literal_tuple(4).
            literal_tuple(4,2).
            literal_tuple(4,3).
            rule(disjunction(8),normal(4)).
            atom_tuple(9).
            atom_tuple(9,6).
            literal_tuple(5).
            literal_tuple(5,2).
            literal_tuple(5,4).
            rule(disjunction(9),normal(5)).
            """)

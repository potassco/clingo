"""
Unit tests for importing objects into libraries and detecting mixing them.
"""

import asyncio

import pytest
from clingo import ast
from clingo.ast import terms
from clingo.control import Control
from clingo.core import Library, Location, Position
from clingo.symbol import Function, Number, import_symbol, parse_term
from util import needs_threads

TERM = 'f("x",(1,b),100000000000,-g)'
STM = 'p(X,"s",f(1)) :- q(X,-a); #count { Y: r(Y) } > 2.'


class TestImport:
    # pylint: disable=attribute-defined-outside-init
    """
    Unit tests for importing objects into libraries and detecting mixing them.
    """

    def setup_method(self, method):
        """
        Create two libraries.
        """
        assert method is not None
        self.lib_a = Library()
        self.lib_b = Library()

    def teardown_method(self, method):
        """
        Release the libraries.
        """
        assert method is not None
        del self.lib_a
        del self.lib_b

    def test_symbol(self):
        """
        Test importing symbols.
        """
        sym = parse_term(self.lib_a, TERM)
        imp = import_symbol(self.lib_b, sym)
        assert imp == parse_term(self.lib_b, TERM)
        assert str(imp) == TERM

    def test_symbol_mixing(self):
        """
        Test that symbols of different libraries cannot be mixed.
        """
        a = Function(self.lib_a, "a")
        with pytest.raises(ValueError, match="different library"):
            Function(self.lib_b, "f", [a])
        assert str(Function(self.lib_b, "f", [import_symbol(self.lib_b, a)])) == "f(a)"
        # small numbers are not stored in a library
        assert str(Function(self.lib_b, "f", [Number(self.lib_a, 1)])) == "f(1)"

    def test_control_mixing(self):
        """
        Test that symbols of other libraries cannot be passed to a control object.
        """
        ctl_a = Control(self.lib_a)
        ctl_a.parse_string("p(a). #program step(k). q(k).")
        ctl_a.ground()
        models = []
        ctl_a.solve(on_model=lambda m: models.append(m.symbols(atoms=True)))
        assert [str(sym) for sym in models[0]] == ["p(a)"]

        # symbols obtained from a model belong to the library of the control object
        ctl_b = Control(self.lib_b)
        ctl_b.parse_string("#program step(k). q(k).")
        with pytest.raises(ValueError, match="different library"):
            ctl_b.ground([("step", [models[0][0]])])
        ctl_b.ground([("step", [import_symbol(self.lib_b, models[0][0])])])

        with ctl_b.backend as bck:
            with pytest.raises(ValueError, match="different library"):
                bck.atom(Function(self.lib_a, "c"))
            bck.atom(Function(self.lib_b, "c"))

    def test_ast(self):
        """
        Test importing ASTs.
        """
        stm = ast.parse_statement(self.lib_a, STM)
        imp = ast.import_ast(self.lib_b, stm)
        assert imp == ast.parse_statement(self.lib_b, STM)
        assert str(imp) == str(stm)

    def test_ast_mixing(self):
        """
        Test that ASTs of different libraries cannot be mixed.
        """
        prg = ast.Program(self.lib_b)
        with pytest.raises(ValueError, match="different library"):
            prg.add(ast.parse_statement(self.lib_a, "a."))
        prg.add(ast.import_ast(self.lib_b, ast.parse_statement(self.lib_a, "a.")))

        pos_a = Position(self.lib_a, "<a>", 1, 1)
        pos_b = Position(self.lib_b, "<b>", 1, 1)
        with pytest.raises(ValueError, match="different library"):
            Location(pos_a, pos_b)
        loc_a = Location(pos_a, pos_a)
        loc_b = Location(pos_b, pos_b)

        sym_a = Function(self.lib_a, "a")
        with pytest.raises(ValueError, match="different library"):
            terms.TermSymbolic(self.lib_b, loc_a, Function(self.lib_b, "a"))
        with pytest.raises(ValueError, match="different library"):
            terms.TermSymbolic(self.lib_b, loc_b, sym_a)

        # child ASTs have to belong to the same library
        arg = terms.TermSymbolic(self.lib_a, loc_a, sym_a)
        with pytest.raises(ValueError, match="different library"):
            terms.TermUnaryOperation(self.lib_b, loc_b, terms.UnaryOperator.Minus, arg)
        imp = ast.import_ast(self.lib_b, arg)
        assert (
            str(
                terms.TermUnaryOperation(
                    self.lib_b, loc_b, terms.UnaryOperator.Minus, imp
                )
            )
            == "-a"
        )

    @needs_threads
    def test_async_mixing(self):
        """
        Test that models of asynchronous solving belong to the library of the control.
        """
        ctl = Control(self.lib_a)
        ctl.parse_string("a.")
        ctl.ground()
        errors = []

        def on_model(m):
            try:
                m.contains(Function(self.lib_b, "a"))
            except ValueError as e:
                errors.append(e)
            assert m.contains(Function(self.lib_a, "a"))

        async def run():
            await ctl.solve_async(asyncio.get_running_loop(), on_model=on_model)

        asyncio.run(run())
        assert len(errors) == 1 and "different library" in str(errors[0])

    def test_join_and_parse_mixing(self):
        """
        Test that programs and controls of different libraries cannot be mixed.
        """
        ctl = Control(self.lib_a)
        with pytest.raises(ValueError, match="different library"):
            ctl.join(ast.Program(self.lib_b))
        ctl.join(ast.Program(self.lib_a))
        with pytest.raises(ValueError, match="different library"):
            ast.parse_string(self.lib_b, "a.", lambda stm: None, control=ctl)
        with pytest.raises(ValueError, match="different library"):
            ast.parse_files(self.lib_b, [], lambda stm: None, control=ctl)
        ast.parse_string(self.lib_a, "a.", lambda stm: None, control=ctl)

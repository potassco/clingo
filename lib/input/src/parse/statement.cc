#include <clingo/input/literal.hh>

#include "parser_state.hh"

namespace CppClingo::Input::Parse {

namespace {

//! Parse an identifier.
auto parse_id(ParserState &state) -> std::optional<String> {
    if (state.expect(TokenType::id)) {
        auto ret = state.str();
        state.consume();
        return ret;
    }
    return std::nullopt;
}

//! Parse an int.
auto parse_int(ParserState &state) -> std::optional<int> {
    if (state.expect(TokenType::num)) {
        if (auto num = state.num().as_int()) {
            state.consume();
            return num;
        }
        return state.expected<std::nullopt>("<int32>");
    }
    return std::nullopt;
}

//! Parse a rule body.
//!
//! Does not consume the terminating dot.
auto parse_body(ParserState &state) -> std::optional<std::vector<BdLit>> {
    auto ret = std::vector<BdLit>{};
    if (state.token() == TokenType::dot) {
        return ret;
    }
    if (auto lit = parse_body_literal(state)) {
        ret.emplace_back(*std::move(lit));
    } else {
        return std::nullopt;
    }
    while (state.token() == TokenType::sem || state.token() == TokenType::comma) {
        state.consume();
        if (auto lit = parse_body_literal(state)) {
            ret.emplace_back(*std::move(lit));
        } else {
            return std::nullopt;
        }
    }
    if (state.token() != TokenType::dot) {
        return state.expected<std::nullopt>(TokenType::comma, TokenType::sem, TokenType::dot);
    }
    return ret;
}

//! Parse an optional rule body as determined by the init token.
auto parse_opt_body(ParserState &state, TokenType init) -> std::optional<std::vector<BdLit>> {
    if (state.branch(init)) {
        return parse_body(state);
    }
    if (state.token() == TokenType::dot) {
        return std::vector<BdLit>{};
    }
    return state.expected<std::nullopt>(init, TokenType::dot);
}

//! Parse an optional priority.
auto parse_prio(ParserState &state) -> std::optional<std::optional<Term>> {
    if (!state.branch(TokenType::at)) {
        return std::make_optional<std::optional<Term>>(std::nullopt);
    }
    if (auto term = parse_term(state)) {
        return term;
    }
    return std::nullopt;
}

//! Parse a condition.
auto parse_cond(ParserState &state) -> std::optional<LitArray> {
    if (state.branch(TokenType::colon)) {
        return state.separated_until(parse_literal, TokenType::comma, TokenType::sem, TokenType::rbrace);
    }
    return LitArray{};
}

//! Parse an optimize element.
auto parse_opt_elem(ParserState &state) -> std::optional<OptimizeElement> {
    if (auto weight = parse_term(state)) {
        if (auto prio = parse_prio(state)) {
            if (auto terms = state.repeat_until(TokenType::comma, parse_term, TokenType::colon, TokenType::sem,
                                                TokenType::rbrace)) {
                if (auto cond = parse_cond(state)) {
                    return OptimizeElement{OptimizeTuple{*std::move(weight), *std::move(prio), *std::move(terms)},
                                           *std::move(cond)};
                }
            }
        }
    }
    return std::nullopt;
}

//! Check if the term captures a signature.
auto check_term_sig(Term const &term) -> std::optional<std::tuple<bool, String, int>> {
    auto get_name = [](Term const &x) -> std::optional<String> {
        if (auto const *y = std::get_if<TermSymbol>(&x)) {
            if (auto sym = y->value(); sym.type() == SymbolType::function && sym.args().empty()) {
                return sym.name();
            }
        }
        return std::nullopt;
    };
    auto get_arity = [](Term const &x) -> std::optional<int> {
        if (auto const *y = std::get_if<TermSymbol>(&x); y && (y->value().type() == SymbolType::number)) {
            return y->value().num().as_int();
        }

        return std::nullopt;
    };
    auto get_bin = [](Term const &x) -> TermBinary const * {
        if (auto const *y = std::get_if<TermBinary>(&x); y && (y->op() == BinaryOperator::div)) {
            return y;
        }

        return nullptr;
    };
    auto get_sign = [](Term const &x) -> Term const * {
        if (auto const *y = std::get_if<TermUnary>(&x); y && (y->op() == UnaryOperator::minus)) {
            return &y->rhs().get();
        }

        return nullptr;
    };
    if (auto const *bin = get_bin(term)) {
        auto const *sub = get_sign(*bin->lhs());
        if (auto name = get_name(sub != nullptr ? *sub : *bin->lhs())) {
            if (auto arity = get_arity(*bin->rhs())) {
                return std::make_tuple(sub != nullptr, *name, *arity);
            }
        }
    }
    return std::nullopt;
}

//! Parse a show statement.
auto parse_show(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::show);
    auto loc = state.loc();
    state.consume();
    if (state.token() == TokenType::dot) {
        state.finish_stm(loc);
        return StmShowNothing{loc};
    }
    // NOTE: the term might be a signature, which folding could make ambiguous
    auto fold = std::exchange(state.fold(), false);
    auto term = parse_term(state);
    state.fold() = fold;
    if (!term) {
        return std::nullopt;
    }
    if (state.branch(TokenType::colon)) {
        if (auto body = parse_body(state)) {
            state.finish_stm(loc);
            return StmShow{loc, *std::move(term), *std::move(body)};
        }
        return std::nullopt;
    }
    if (state.token() != TokenType::dot) {
        return state.expected<std::nullopt>(TokenType::dot, TokenType::colon);
    }
    state.finish_stm(loc);
    auto res = check_term_sig(*term);
    if (!res) {
        return StmShow{loc, *std::move(term), {}};
    }
    auto [sign, name, arity] = *std::move(res);
    auto value = true;
    if (state.branch(TokenType::lbrack)) {
        if (!state.expect(TokenType::id)) {
            return std::nullopt;
        }
        auto id = state.str();
        if (id == "false") {
            value = false;
        } else if (id != "true") {
            return state.expected<std::nullopt>("'true'", "'false'");
        }
        state.consume();
        if (!state.finish_stm(loc, TokenType::rbrack)) {
            return std::nullopt;
        }
    }
    return StmShowSig{loc, name, sign, arity, value};
}

//! Parse an optimize statement.
auto parse_optimize(ParserState &state) -> std::optional<Stm> {
    bool min = state.token() == TokenType::minimize;
    auto loc = state.loc();
    // consume <optimize>
    state.consume();
    if (auto elems = state.delimited(TokenType::lbrace, parse_opt_elem, TokenType::sem, TokenType::rbrace)) {
        // consume rbrace
        state.consume();
        if (state.finish_stm(loc, TokenType::dot)) {
            return StmOptimize{loc, min ? OptimizeType::minimize : OptimizeType::maximize, *std::move(elems)};
        }
    }
    return std::nullopt;
}

//! Parse a weak constraint.
auto parse_weak(ParserState &state) -> std::optional<Stm> {
    auto loc = state.loc();
    // consume :~
    state.consume();
    if (auto body = parse_body(state)) {
        // consume dot
        state.consume();
        if (state.skip(TokenType::lbrack)) {
            if (auto weight = parse_term(state)) {
                if (auto prio = parse_prio(state)) {
                    if (auto terms = state.repeat_until(TokenType::comma, parse_term, TokenType::rbrack)) {
                        if (state.finish_stm(loc, TokenType::rbrack)) {
                            return StmWeakConstraint{
                                loc, *std::move(body),
                                OptimizeTuple{*std::move(weight), *std::move(prio), *std::move(terms)}};
                        }
                    }
                }
            }
        }
    }
    return std::nullopt;
}

//! Parse an integrity constraint.
auto parse_constraint(ParserState &state) -> std::optional<Stm> {
    auto loc = state.loc();
    auto loc_head = state.loc();
    // consume :-
    state.consume();
    if (auto body = parse_body(state)) {
        state.finish_stm(loc);
        return StmRule{loc, HdLit{std::in_place_type<HdLitSimple>, LitBool{loc_head, Sign::none, false}},
                       *std::move(body)};
    }
    return std::nullopt;
}

//! Parse a rule.
auto parse_rule(ParserState &state) -> std::optional<Stm> {
    if (auto hd = parse_head_literal(state)) {
        auto loc = location(*hd);
        if (auto body = parse_opt_body(state, TokenType::if_)) {
            state.finish_stm(loc);
            return StmRule{loc, *std::move(hd), *std::move(body)};
        }
    }
    return std::nullopt;
}

//! Parse a defined statement.
auto parse_defined(ParserState &state) -> std::optional<Stm> {
    auto loc = state.loc();
    assert(state.token() == TokenType::defined);
    state.consume();
    bool sign = state.branch(TokenType::minus);
    auto name = parse_id(state);
    if (!name || !state.skip(TokenType::slash)) {
        return std::nullopt;
    }
    auto arity = parse_int(state);
    if (!arity || !state.finish_stm(loc, TokenType::dot)) {
        return std::nullopt;
    }
    return StmDefined{loc, *name, sign, *arity};
}

//! Parse the optional arguments of a signed atom whose name has already been consumed.
//!
//! The location of the sign starts at the optional minus and the one of the
//! atom at the name; both end after the name.
auto parse_atom_args(ParserState &state, String name, Location loc_sign, Location loc_atom, bool sign)
    -> std::optional<Term> {
    // arguments
    if (state.token() != TokenType::lpar) {
        return std::make_optional<Term>(std::in_place_type<TermSymbol>, loc_sign,
                                        state.store().fun_ref(name, {}, sign));
    }
    auto args = parse_args(state);
    if (!args) {
        return std::nullopt;
    }
    loc_sign += state.cursor_pos();
    loc_atom += state.cursor_pos();
    // consume closing paren
    state.consume();
    auto atom = std::optional<Term>{};
    atom.emplace(std::in_place_type<TermFunction>, loc_atom, name, *std::move(args), false);
    if (sign) {
        atom = Term{std::in_place_type<TermUnary>, loc_sign, UnaryOperator::minus, *std::move(atom)};
    }
    return atom;
}

//! Parse a project statement.
auto parse_project(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::project);
    auto loc = state.loc();
    // consume #project
    state.consume();
    auto loc_sign = state.loc();
    // optional minus
    bool sign = state.branch(TokenType::minus);
    auto loc_atom = state.loc();
    if (!state.expect(TokenType::id)) {
        return std::nullopt;
    }
    auto name = state.str();
    loc_sign += state.cursor_pos();
    loc_atom += state.cursor_pos();
    // consume name
    state.consume();
    // signature
    if (state.branch(TokenType::slash)) {
        auto arity = parse_int(state);
        if (!arity || !state.finish_stm(loc, TokenType::dot)) {
            return std::nullopt;
        }
        return StmProjectSig{loc, name, sign, *arity};
    }
    auto atom = parse_atom_args(state, name, loc_sign, loc_atom, sign);
    if (!atom) {
        return std::nullopt;
    }
    auto body = parse_opt_body(state, TokenType::colon);
    if (!body) {
        return std::nullopt;
    }
    state.finish_stm(loc);
    return StmProject{loc, *std::move(atom), *std::move(body)};
}

//! Parse a single edge.
auto parse_single_edge(ParserState &state) -> std::optional<Edge> {
    if (auto u = parse_term(state)) {
        if (state.skip(TokenType::comma)) {
            if (auto v = parse_term(state)) {
                return Edge{*std::move(u), *std::move(v)};
            }
        }
    }
    return std::nullopt;
}

//! Parse an edge statement.
auto parse_edge(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::edge);
    auto loc = state.loc();
    state.consume();
    if (auto edges = state.delimited(TokenType::lpar, parse_single_edge, TokenType::sem, TokenType::rpar)) {
        // consume rpar
        state.consume();
        if (auto body = parse_opt_body(state, TokenType::colon)) {
            state.finish_stm(loc);
            return StmEdge{loc, *std::move(edges), *std::move(body)};
        }
    }
    return std::nullopt;
}

//! Parse a signed atom.
auto parse_atom(ParserState &state) -> std::optional<Term> {
    auto loc_sign = state.loc();
    // optional minus
    bool sign = state.branch(TokenType::minus);
    auto loc_atom = state.loc();
    if (!state.expect(TokenType::id)) {
        return std::nullopt;
    }
    auto name = state.str();
    loc_sign += state.cursor_pos();
    loc_atom += state.cursor_pos();
    // consume name
    state.consume();
    return parse_atom_args(state, name, loc_sign, loc_atom, sign);
}

//! Parse a heuristic statement.
auto parse_heuristic(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::heuristic);
    auto loc = state.loc();
    // consume #heuristic
    state.consume();
    if (auto atom = parse_atom(state)) {
        if (auto body = parse_opt_body(state, TokenType::colon)) {
            // consume dot
            state.finish_stm(loc);
            // tuple
            if (state.skip(TokenType::lbrack)) {
                if (auto weight = parse_term(state)) {
                    if (auto prio = parse_prio(state)) {
                        if (state.skip(TokenType::comma)) {
                            if (auto type = parse_term(state)) {
                                if (state.finish_stm(loc, TokenType::rbrack)) {
                                    return StmHeuristic{loc,
                                                        *std::move(atom),
                                                        *std::move(body),
                                                        *std::move(weight),
                                                        *std::move(prio),
                                                        *std::move(type)};
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return std::nullopt;
}

//! Parse an external statement.
auto parse_external(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::external);
    auto loc = state.loc();
    // consume #external
    state.consume();
    if (auto atom = parse_atom(state)) {
        if (auto body = parse_opt_body(state, TokenType::colon)) {
            // consume dot
            state.finish_stm(loc);
            // tuple
            if (!state.branch(TokenType::lbrack)) {
                return StmExternal{loc, *std::move(atom), *std::move(body)};
            }
            if (auto type = parse_term(state)) {
                if (state.finish_stm(loc, TokenType::rbrack)) {
                    return StmExternal{loc, *std::move(atom), *std::move(body), std::move(type)};
                }
            }
        }
    }
    return std::nullopt;
}

//! Parse a script statement.
auto parse_script(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::script);
    auto loc = state.loc();
    // consume #script
    state.consume();
    if (!state.skip(TokenType::lpar)) {
        return std::nullopt;
    }
    auto type = parse_id(state);
    if (!type || !state.expect(TokenType::rpar)) {
        return std::nullopt;
    }
    // consume closing parenthesis lexing the script
    state.consume(Condition::script);
    if (!state.expect(TokenType::script_content)) {
        return std::nullopt;
    }
    auto value = state.str();
    state.consume();
    if (!state.skip(TokenType::script_end) || !state.finish_stm(loc, TokenType::dot)) {
        return std::nullopt;
    }
    return StmScript{loc, *type, value};
}

//! Parse an include statement.
auto parse_include(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::include);
    auto loc = state.loc();
    state.consume(Condition::include);
    if (state.expect(TokenType::str, TokenType::str_include)) {
        auto sys = state.token() == TokenType::str;
        auto value = state.str();
        state.consume();
        if (state.finish_stm(loc, TokenType::dot)) {
            return StmInclude{loc, sys ? IncludeType::system : IncludeType::inbuild, value};
        }
    }
    return std::nullopt;
}

//! Parse an id vector enclosed in parentheses.
auto parse_args_id(ParserState &state) -> std::optional<std::vector<String>> {
    if (state.token() != TokenType::lpar) {
        return std::vector<String>{};
    }
    auto args = state.delimited(TokenType::lpar, parse_id, TokenType::comma, TokenType::rpar);
    if (args) {
        state.consume();
    }
    return args;
}

//! Parse a program statement.
auto parse_program(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::program);
    auto loc = state.loc();
    state.consume();
    if (auto name = parse_id(state)) {
        if (auto args = parse_args_id(state)) {
            if (state.finish_stm(loc, TokenType::dot)) {
                return StmProgram{loc, *name, *args};
            }
        }
    }
    return std::nullopt;
}

//! Parse the optional precedence of a statement after its dot.
//!
//! Advances the location to the end of the tuple.
auto parse_precedence(ParserState &state, Location &loc) -> std::optional<Precedence> {
    if (!state.branch(TokenType::lbrack)) {
        return Precedence::default_;
    }
    auto type = Precedence::default_;
    if (state.token() == TokenType::id && state.view() == "override") {
        type = Precedence::override_;
    } else if (state.token() != TokenType::id || state.view() != "default") {
        return state.expected<std::nullopt>("'default'", "'override'");
    }
    state.consume();
    if (!state.finish_stm(loc, TokenType::rbrack)) {
        return std::nullopt;
    }
    return type;
}

//! Parse a const statement.
auto parse_const(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::const_);
    auto loc = state.loc();
    state.consume();
    if (auto name = parse_id(state)) {
        if (state.skip(TokenType::eq)) {
            if (auto term = parse_term(state)) {
                if (state.finish_stm(loc, TokenType::dot)) {
                    if (auto type = parse_precedence(state, loc)) {
                        return StmConst{loc, *type, *name, *std::move(term)};
                    }
                }
            }
        }
    }
    return std::nullopt;
}

//! Parse a parts statement.
auto parse_parts(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::parts);
    auto loc = state.loc();
    state.consume();
    if (auto parts = parse_program_parts(state, TokenType::dot)) {
        if (state.finish_stm(loc, TokenType::dot)) {
            if (auto type = parse_precedence(state, loc)) {
                return StmParts{loc, *type, *std::move(parts)};
            }
        }
    }
    return std::nullopt;
}

//! The type of a theory operator.
//!
//! Does not consume the last token.
auto parse_op_type(ParserState &state) -> std::optional<TheoryOpType> {
    if (state.token() == TokenType::id) {
        auto view = state.view();
        if (view == "unary") {
            return TheoryOpType::unary;
        }
        if (view == "binary") {
            state.consume();
            if (state.expect(TokenType::comma)) {
                state.consume();
                if (state.token() == TokenType::id) {
                    auto view = state.view();
                    if (view == "left") {
                        return TheoryOpType::binary_left;
                    }
                    if (view == "right") {
                        return TheoryOpType::binary_right;
                    }
                }
                return state.expected<std::nullopt>("'left'", "'right'");
            }
            return std::nullopt;
        }
    }
    return state.expected<std::nullopt>("'unary'", "'binary'");
}

//! Parse a theory operator definition.
auto parse_op_def(ParserState &state) -> std::optional<TheoryOpDefinition> {
    if (state.expect(TokenType::theory_op)) {
        auto loc = state.loc();
        auto op = state.str();
        state.consume();
        // NOTE: a single colon, semicolon, or dot does not lex as an operator
        if (auto view = op.view(); state.token() != TokenType::colon && view.ends_with(':') &&
                                   (view.size() > 2 || (view.size() == 2 && view.find_first_of(":;.") != 0))) {
            CLINGO_REPORT_LOC(state.log(), error, state.loc())
                << "expected one of ':' but got " << state.token() << " (missing space in `"
                << view.substr(0, view.size() - 1) << " :`?)";
            return std::nullopt;
        }
        if (state.skip(TokenType::colon)) {
            if (auto prio = parse_int(state)) {
                if (state.skip(TokenType::comma)) {
                    if (auto type = parse_op_type(state)) {
                        loc += state.cursor_pos();
                        // NOTE: the separator after the definition is lexed in
                        // normal mode so that it is not joined with the next
                        // operator
                        state.consume(Condition::normal);
                        return TheoryOpDefinition{loc, op, *prio, *type};
                    }
                }
            }
        }
    }
    return std::nullopt;
}

//! The a theory term definition.
auto parse_term_def(ParserState &state) -> std::optional<TheoryTermDefinition> {
    assert(state.token() == TokenType::id);
    auto loc = state.loc();
    auto name = state.str();
    state.consume();
    auto sc = set_condition{state, Condition::theory, Condition::normal};
    if (auto op_defs = state.delimited(TokenType::lbrace, parse_op_def, TokenType::sem, TokenType::rbrace)) {
        loc += state.cursor_pos();
        // NOTE: the token after the closing brace belongs to the theory
        // definition, which is lexed in normal mode
        state.consume(Condition::normal);
        return TheoryTermDefinition{loc, name, *std::move(op_defs)};
    }
    return std::nullopt;
}

//! Parse a single operator.
auto parse_op(ParserState &state) -> std::optional<String> {
    if (state.expect(TokenType::theory_op)) {
        auto op = state.str();
        state.consume();
        return op;
    }
    return std::nullopt;
}

//! The a theory guard definition.
auto parse_guard_def(ParserState &state) -> std::optional<std::optional<TheoryRGuardDefinition>> {
    if (state.token() == TokenType::lbrace) {
        auto pt = [](ParserState &state) {
            auto sc = set_condition{state, Condition::theory, Condition::normal};
            return state.delimited(TokenType::lbrace, parse_op, TokenType::comma, TokenType::rbrace);
        };
        if (auto ops = pt(state)) {
            state.consume();
            if (state.skip(TokenType::comma)) {
                if (auto term = parse_id(state)) {
                    if (state.skip(TokenType::comma)) {
                        return std::make_optional<TheoryRGuardDefinition>(*ops, *term);
                    }
                }
            }
        }
        return std::nullopt;
    }
    return std::optional<TheoryRGuardDefinition>{};
}

//! The a theory atom definition.
auto parse_atom_def(ParserState &state) -> std::optional<TheoryAtomDefinition> {
    auto loc = state.loc();
    if (!state.skip(TokenType::amp)) {
        return std::nullopt;
    }
    auto name = parse_id(state);
    if (!name || !state.skip(TokenType::slash)) {
        return std::nullopt;
    }
    auto num = parse_int(state);
    if (!num || !state.skip(TokenType::colon)) {
        return std::nullopt;
    }
    auto term = parse_id(state);
    if (!term || !state.skip(TokenType::comma)) {
        return std::nullopt;
    }
    auto guard = parse_guard_def(state);
    if (!guard || !state.expect(TokenType::id)) {
        return std::nullopt;
    }
    auto view = state.view();
    auto type = TheoryAtomType::any;
    if (view == "head") {
        type = TheoryAtomType::head;
    } else if (view == "body") {
        type = TheoryAtomType::body;
    } else if (view == "directive") {
        type = TheoryAtomType::directive;
    } else if (view != "any") {
        return state.expected<std::nullopt>("'head'", "'body'", "'directive'", "'any'");
    }
    loc += state.cursor_pos();
    state.consume();
    return TheoryAtomDefinition{loc, *name, *num, *term, *std::move(guard), type};
}

//! Parse a theory term or atom definition and append it to the given vectors.
auto parse_theory_def(ParserState &state, std::vector<TheoryTermDefinition> &term_defs,
                      std::vector<TheoryAtomDefinition> &atom_defs) -> bool {
    if (!state.expect(TokenType::id, TokenType::amp)) {
        return false;
    }
    if (state.token() == TokenType::id) {
        auto term_def = parse_term_def(state);
        if (!term_def) {
            return false;
        }
        term_defs.emplace_back(*std::move(term_def));
        return true;
    }
    auto atom_def = parse_atom_def(state);
    if (!atom_def) {
        return false;
    }
    atom_defs.emplace_back(*std::move(atom_def));
    return true;
}

//! Parse a theory statement.
//!
//! Term and atom definitions are separated by semicolons and can be given in
//! any order.
auto parse_theory(ParserState &state) -> std::optional<Stm> {
    assert(state.token() == TokenType::theory);
    auto loc = state.loc();
    state.consume();
    auto name = parse_id(state);
    if (!name || !state.skip(TokenType::lbrace)) {
        return std::nullopt;
    }
    auto term_defs = std::vector<TheoryTermDefinition>{};
    auto atom_defs = std::vector<TheoryAtomDefinition>{};
    if (state.token() != TokenType::rbrace) {
        do {
            if (!parse_theory_def(state, term_defs, atom_defs)) {
                return std::nullopt;
            }
        } while (state.branch(TokenType::sem));
        if (!state.expect(TokenType::sem, TokenType::rbrace)) {
            return std::nullopt;
        }
    }
    state.consume();
    if (!state.finish_stm(loc, TokenType::dot)) {
        return std::nullopt;
    }
    return StmTheory{loc, *name, std::move(term_defs), std::move(atom_defs)};
}

} // namespace

auto parse_args(ParserState &state) -> std::optional<PoolArray> {
    assert(state.token() == TokenType::lpar);
    // consume the opening parenthesis
    state.consume();
    // parse arguments
    auto args = std::vector<ArgumentTuple>{};
    std::vector<Argument> tup;
    while (true) {
        if (state.token() == TokenType::rpar) {
            args.emplace_back(std::move(tup));
            return args;
        }
        if (state.branch(TokenType::sem)) {
            args.emplace_back(std::move(tup));
            tup.clear();
            continue;
        }
        if (state.token() != TokenType::star && !check_term(state.token())) {
            return state.expected<std::nullopt>(TokenType::star, "<term>");
        }
        if (state.token() == TokenType::star) {
            tup.emplace_back(Projection{state.loc()});
            state.consume();
        } else if (auto term = parse_term(state); term) {
            tup.emplace_back(*std::move(term));
        } else {
            return std::nullopt;
        }
        if (state.branch(TokenType::comma)) {
            if (state.token() == TokenType::rpar || state.token() == TokenType::sem) {
                return state.expected<std::nullopt>(TokenType::star, "<term>");
            }
        } else if (state.token() != TokenType::rpar && state.token() != TokenType::sem) {
            return state.expected<std::nullopt>(TokenType::comma, TokenType::rpar, TokenType::sem);
        }
    }
}

auto parse_statement(ParserState &state) -> std::optional<Stm> {
    state.trailer() = false;
    switch (state.token()) {
        case TokenType::if_: {
            return parse_constraint(state);
        }
        case TokenType::wif: {
            return parse_weak(state);
        }
        case TokenType::minimize:
        case TokenType::maximize: {
            return parse_optimize(state);
        }
        case TokenType::show: {
            return parse_show(state);
        }
        case TokenType::const_: {
            return parse_const(state);
        }
        case TokenType::parts: {
            return parse_parts(state);
        }
        case TokenType::defined: {
            return parse_defined(state);
        }
        case TokenType::project: {
            return parse_project(state);
        }
        case TokenType::edge: {
            return parse_edge(state);
        }
        case TokenType::external: {
            return parse_external(state);
        }
        case TokenType::heuristic: {
            return parse_heuristic(state);
        }
        case TokenType::script: {
            return parse_script(state);
        }
        case TokenType::include: {
            return parse_include(state);
        }
        case TokenType::program: {
            return parse_program(state);
        }
        case TokenType::theory: {
            return parse_theory(state);
        }
        default: {
            // TODO: better error message possible by considering the lookahead tokens
            // However, a statement can start with a lot of different tokens...
            return parse_rule(state);
        }
    }
}

auto recover(ParserState &state) -> bool {
    // NOTE: errors in tuples after the dot of a statement are recovered from
    // at the closing bracket
    bool brack = state.trailer();
    bool dot = brack;
    while (true) {
        switch (state.token()) {
            case TokenType::dot: {
                state.consume();
                dot = true;
                continue;
            }
            case TokenType::lbrack: {
                state.consume();
                brack = true;
                continue;
            }
            case TokenType::error_bc: {
                return false;
            }
            case TokenType::error: {
                state.consume();
                continue;
            }
            case TokenType::end: {
                return false;
            }
            case TokenType::rbrack: {
                state.consume();
                brack = false;
                continue;
            }
            default: {
                if (brack || !dot) {
                    state.consume();
                    continue;
                }
                return true;
            }
        }
    }
}

auto scan_statement(ParserState &state) -> std::pair<std::optional<Stm>, bool> {
    assert(!state.has_stms());
    // parse statement
    if (state.token() == TokenType::end) {
        return {std::nullopt, true};
    }
    if (auto stm = parse_statement(state)) {
        return {std::move(stm), true};
    }
    // error recovery
    while (true) {
        if (!recover(state)) {
            return {std::nullopt, false};
        }
        if (auto stm = parse_statement(state)) {
            return {std::move(stm), false};
        }
    }
}

} // namespace CppClingo::Input::Parse

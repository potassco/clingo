#include <clingo/input/literal.hh>

#include <clingo/input/rewrite/analyze.hh>

#include "parser_state.hh"

namespace CppClingo::Input::Parse {

auto check_relation(TokenType token) -> std::optional<Relation> {
    switch (token) {
        case TokenType::lt: {
            return Relation::less;
        }
        case TokenType::le: {
            return Relation::less_equal;
        }
        case TokenType::gt: {
            return Relation::greater;
        }
        case TokenType::ge: {
            return Relation::greater_equal;
        }
        case TokenType::eq:
        case TokenType::eqeq: {
            return Relation::equal;
        }
        case TokenType::ne: {
            return Relation::not_equal;
        }
        default: {
            return std::nullopt;
        }
    }
}

auto cont_literal(ParserState &state, Position pos, Sign sign, Term term, Relation rel) -> std::optional<Lit> {
    auto guards = std::vector<Guard>{};
    while (true) {
        auto rhs = parse_term(state);
        if (!rhs) {
            return std::nullopt;
        }
        guards.emplace_back(rel, *std::move(rhs));
        auto next = check_relation(state.token());
        if (!next) {
            break;
        }
        rel = *next;
        state.consume();
    }
    // NOTE: the current token already follows the literal
    auto end = location(guards.back().second).end();
    return Lit{std::in_place_type<LitComparison>, Location{pos, end}, sign, std::move(term), std::move(guards)};
}

namespace {

//! Check if the given term is a parenthesized term or its classical negation.
auto is_paren(ParserState &state, Term const &term) -> bool {
    auto const &paren = state.paren();
    if (!paren) {
        return false;
    }
    if (auto const *un = std::get_if<TermUnary>(&term); un != nullptr && un->op() == UnaryOperator::minus) {
        return location(*un->rhs()) == *paren;
    }
    return location(term) == *paren;
}

} // namespace

auto cont_literal(ParserState &state, Position pos, Sign sign, Term term) -> std::optional<Lit> {
    if (auto rel = check_relation(state.token())) {
        state.consume();
        return cont_literal(state, pos, sign, std::move(term), *rel);
    }
    // NOTE: like in clingo 5, atoms must not be enclosed in parentheses
    if (is_atom(term) && !is_paren(state, term)) {
        auto end = location(term).end();
        return Lit{std::in_place_type<LitSymbolic>, Location{pos, end}, sign, std::move(term)};
    }
    return state.expected<std::nullopt>("<relation>");
}

auto cont_literal(ParserState &state, Position pos, Sign sign) -> std::optional<Lit> {
    if (bool val = state.token() == TokenType::true_; val || state.token() == TokenType::false_) {
        auto ret = Lit{std::in_place_type<LitBool>, Location{pos, state.cursor_pos()}, sign, val};
        state.consume();
        return ret;
    }

    if (!check_term(state.token())) {
        return state.expected<std::nullopt>(TokenType::true_, TokenType::false_, "<term>");
    }
    if (auto term = parse_term(state); term) {
        return cont_literal(state, pos, sign, *std::move(term));
    }

    return std::nullopt;
}

auto parse_sign(ParserState &state) -> Sign {
    auto sign = Sign::none;
    if (state.branch(TokenType::not_)) {
        sign = Sign::once;
    }
    if (state.branch(TokenType::not_)) {
        sign = Sign::twice;
    }
    return sign;
}

auto parse_literal(ParserState &state) -> std::optional<Lit> {
    auto pos = state.token_pos();
    auto sign = parse_sign(state);

    return cont_literal(state, pos, sign);
}

} // namespace CppClingo::Input::Parse

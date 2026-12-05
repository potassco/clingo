#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/check_syntax.hh>

#include <clingo/util/enum.hh>
#include <clingo/util/type_traits.hh>

#include <algorithm>

namespace CppClingo::Input {

namespace {

//! Flags controlling which terms are permitted.
enum class SyntaxCheck : uint8_t {
    none = 0,     //!< no restrictions
    project = 1,  //!< permit projections
    is_const = 2, //!< restrict to terms permitted in constant definitions
};

CLINGO_ENABLE_BITSET_ENUM(SyntaxCheck);

//! Check terms, literals, and statements that are not ensured by the parser.
//!
//! Projections are only permitted in the arguments of symbolic literals in
//! the body, in conditions, and in negative literals. There, they can be
//! nested in symbolic functions, their classical negations, and tuples but
//! not in arithmetic terms, external functions, or format strings.
class CheckSyntax {
  public:
    explicit CheckSyntax(Logger &log) : log_{&log} {}

    // expressions that can be ignored

    template <class T> auto operator()([[maybe_unused]] T const &x) const -> bool {
        static_assert(
            Util::is_among<T, StmScript, StmInclude, StmProgram, StmComment, StmShowNothing, StmShowSig, StmTheory,
                           StmDefined, StmParts, StmProjectSig, TheoryTermSymbol, TheoryTermVariable>);
        return true;
    }

    template <class T> auto operator()([[maybe_unused]] T const &x, [[maybe_unused]] SyntaxCheck check) const -> bool {
        static_assert(Util::is_among<T, LitBool, TermSymbol, FormatFieldLiteral>);
        return true;
    }

    // terms

    auto operator()(Term const &term, SyntaxCheck check = SyntaxCheck::none) const -> bool {
        return std::visit(*this, term, std::variant<SyntaxCheck>{check});
    }

    auto operator()(TermVariable const &term, SyntaxCheck check) const -> bool {
        if (intersects(check, SyntaxCheck::is_const)) {
            CLINGO_REPORT_LOC(*log_, error, term.loc()) << "variables not permitted in this context";
            return false;
        }
        return true;
    }

    auto operator()(FormatFieldExpression const &field, SyntaxCheck check) const -> bool {
        return (*this)(*field.lhs(), check);
    }

    auto operator()(TermFormatString const &term, SyntaxCheck check) const -> bool {
        check &= ~SyntaxCheck::project;
        return std::ranges::all_of(term.elems(), [this, check](auto const &elem) {
            return std::visit(*this, elem, std::variant<SyntaxCheck>{check});
        });
    }

    auto operator()(Projection const &pro, SyntaxCheck check) const -> bool {
        if (!intersects(check, SyntaxCheck::project)) {
            CLINGO_REPORT_LOC(*log_, error, pro.loc()) << "projection not permitted in this context";
            return false;
        }
        return true;
    }

    auto operator()(Argument const &elem, SyntaxCheck check) const -> bool {
        return std::visit(*this, elem, std::variant<SyntaxCheck>{check});
    }

    auto operator()(ArgumentTuple const &tuple, SyntaxCheck check) const -> bool {
        return std::ranges::all_of(
            tuple.elems(), [this, check](auto const &project_or_term) { return (*this)(project_or_term, check); });
    }

    auto operator()(TupleElement const &elem, SyntaxCheck check) const -> bool {
        return std::visit(*this, elem, std::variant<SyntaxCheck>{check});
    }

    auto operator()(TermTuple const &term, SyntaxCheck check) const -> bool {
        if (intersects(check, SyntaxCheck::is_const) && term.pool().size() != 1) {
            CLINGO_REPORT_LOC(*log_, error, term.loc()) << "pools not permitted in this context";
            return false;
        }
        return std::ranges::all_of(term.pool(),
                                   [this, check](auto const &tuple_or_term) { return (*this)(tuple_or_term, check); });
    }

    auto operator()(TermFunction const &term, SyntaxCheck check) const -> bool {
        if (intersects(check, SyntaxCheck::is_const)) {
            if (term.external()) {
                CLINGO_REPORT_LOC(*log_, error, term.loc()) << "external functions not permitted in this context";
                return false;
            }
            if (term.pool().size() != 1) {
                CLINGO_REPORT_LOC(*log_, error, term.loc()) << "pools not permitted in this context";
                return false;
            }
        }
        if (term.external()) {
            check &= ~SyntaxCheck::project;
        }
        return std::ranges::all_of(term.pool(), [this, check](auto const &tuple) { return (*this)(tuple, check); });
    }

    auto operator()(TermAbs const &term, SyntaxCheck check) const -> bool {
        if (intersects(check, SyntaxCheck::is_const) && term.pool().size() != 1) {
            CLINGO_REPORT_LOC(*log_, error, term.loc()) << "pools not permitted in this context";
            return false;
        }
        check &= SyntaxCheck::is_const;
        return std::ranges::all_of(term.pool(), [this, check](auto const &term) { return (*this)(term, check); });
    }

    auto operator()(TermUnary const &term, SyntaxCheck check) const -> bool {
        // NOTE: classical negation of a symbolic function is not arithmetic
        if (!is_atom(term)) {
            check &= SyntaxCheck::is_const;
        }
        return (*this)(*term.rhs(), check);
    }

    auto operator()(TermBinary const &term, SyntaxCheck check) const -> bool {
        if (intersects(check, SyntaxCheck::is_const) && term.op() == BinaryOperator::dots) {
            CLINGO_REPORT_LOC(*log_, error, term.loc()) << "intervals not permitted in this context";
            return false;
        }
        check &= SyntaxCheck::is_const;
        return (*this)(*term.lhs(), check) && (*this)(*term.rhs(), check);
    }

    // theory terms

    auto operator()(TheoryTerm const &term) const -> bool { return std::visit(*this, term); }

    auto operator()(TheoryTermTuple const &term) const -> bool { return std::ranges::all_of(term.elems(), *this); }

    auto operator()(TheoryTermFunction const &term) const -> bool { return std::ranges::all_of(term.args(), *this); }

    auto operator()(TheoryTermUnparsed const &term) const -> bool {
        // NOTE: the parser only creates non-empty sequences with operators
        // between consecutive terms but the API permits arbitrary ones
        auto const &elems = term.elems();
        if (elems.empty() ||
            std::any_of(elems.begin() + 1, elems.end(), [](auto const &elem) { return elem.ops().empty(); })) {
            CLINGO_REPORT_LOC(*log_, error, term.loc()) << "invalid unparsed theory term";
            return false;
        }
        return std::ranges::all_of(elems, [this](auto const &elem) { return (*this)(elem.term()); });
    }

    // literals

    auto operator()(Lit const &lit, SyntaxCheck check) const -> bool {
        return std::visit(*this, lit, std::variant<SyntaxCheck>{check});
    }

    auto operator()(LitComparison const &lit, [[maybe_unused]] SyntaxCheck check) const -> bool {
        return (*this)(lit.lhs()) &&
               std::ranges::all_of(lit.rhs(), [this](auto &guard) { return (*this)(guard.second); });
    }

    auto operator()(LitSymbolic const &lit, SyntaxCheck check) const -> bool {
        if (!check_atom_(lit)) {
            return false;
        }
        if (lit.sign() != Sign::none) {
            check = SyntaxCheck::project;
        }
        return (*this)(lit.term(), check);
    }

    // conditional literal

    auto operator()(LitArray const &lits) const -> bool {
        return std::ranges::all_of(lits, [this](auto const &lit) { return (*this)(lit, SyntaxCheck::project); });
    }

    auto operator()(CondLit const &lit, SyntaxCheck check = SyntaxCheck::none) const -> bool {
        return (*this)(lit.lit(), check) && (*this)(lit.cond());
    }

    // aggregate

    auto operator()(LGuard guard) const -> bool { return !guard.has_value() || (*this)(guard->first); }

    auto operator()(RGuard guard) const -> bool { return !guard.has_value() || (*this)(guard->second); }

    auto operator()(TermArray const &terms) const -> bool {
        return std::ranges::all_of(terms, [this](auto const &term) { return (*this)(term); });
    }

    template <bool HasSign> auto operator()(SetAggregate<HasSign> const &lit) const -> bool {
        return std::ranges::all_of(lit.elems(),
                                   [this](auto const &elem) {
                                       bool res = true;
                                       // NOTE: we do not support projection in
                                       // negated symbolic literals in set
                                       // aggregates
                                       if (auto *sym = std::get_if<LitSymbolic>(&elem.lit())) {
                                           res = check_atom_(*sym) && (*this)(sym->term(), SyntaxCheck::none);
                                       } else {
                                           res = (*this)(elem.lit(), SyntaxCheck::none);
                                       }
                                       return res && (*this)(elem.cond());
                                   }) &&
               (*this)(lit.lhs()) && (*this)(lit.rhs());
    }

    // theory

    template <bool HasSign> auto operator()(TheoryAtom<HasSign> const &atom) const -> bool {
        // NOTE: the parser only creates theory atoms with valid names but the
        // API permits arbitrary terms
        auto const *sym = std::get_if<TermSymbol>(&atom.name());
        if (!is_atom(atom.name()) || std::holds_alternative<TermUnary>(atom.name()) ||
            (sym != nullptr && sym->value().has_sign())) {
            CLINGO_REPORT_LOC(*log_, error, atom.loc()) << "invalid theory atom name";
            return false;
        }
        return (*this)(atom.name()) &&
               std::ranges::all_of(atom.elems(),
                                   [this](auto const &elem) {
                                       return std::ranges::all_of(elem.tuple(), *this) && (*this)(elem.cond());
                                   }) &&
               (!atom.rhs() || (*this)(atom.rhs()->term()));
    }

    // head literal

    auto operator()(HdLit const &lit) const -> bool { return std::visit(*this, lit); }

    auto operator()(HdLitSimple const &lit) const -> bool { return (*this)(lit.lit(), SyntaxCheck::none); }

    auto operator()(HdLitDisjunction const &lit) const -> bool {
        return std::ranges::all_of(lit.elems(), [this](auto const &elem) {
            return std::visit([this](auto const &elem) { return (*this)(elem, SyntaxCheck::none); }, elem);
        });
    }

    auto operator()(HdLitAggregate const &lit) const -> bool {
        return std::ranges::all_of(lit.elems(),
                                   [this](auto const &elem) {
                                       return (*this)(elem.tuple()) && (*this)(elem.lit(), SyntaxCheck::none) &&
                                              (*this)(elem.cond());
                                   }) &&
               (*this)(lit.lhs()) && (*this)(lit.rhs());
    }

    // body literal

    auto operator()(BdLit const &lit) const -> bool { return std::visit(*this, lit); }

    auto operator()(BdLitSimple const &lit) const -> bool { return (*this)(lit.lit(), SyntaxCheck::project); }

    auto operator()(BdLitConjunction const &lit) const -> bool { return (*this)(lit.lit(), SyntaxCheck::project); }

    auto operator()(BdLitAggregate const &lit) const -> bool {
        return std::ranges::all_of(
                   lit.elems(), [this](auto const &elem) { return (*this)(elem.tuple()) && (*this)(elem.cond()); }) &&
               (*this)(lit.lhs()) && (*this)(lit.rhs());
    }

    auto operator()(BdLitSort const &lit) const -> bool {
        return (*this)(lit.lhs()) && std::ranges::all_of(lit.elems(), [this](auto const &elem) {
                   return (*this)(elem.tuple()) && (*this)(elem.cond());
               });
    }

    // statement

    auto operator()(std::optional<Term> const &term) const -> bool { return (!term || (*this)(*term)); }

    auto operator()(BdLitArray const &lits) const -> bool { return std::ranges::all_of(lits, *this); }

    auto operator()(Stm const &stm) const -> bool { return std::visit(*this, stm); }

    auto operator()(StmRule const &stm) const -> bool {
        return (*this)(stm.head()) && std::ranges::all_of(stm.body(), *this);
    }

    auto operator()(OptimizeTuple const &tuple) const -> bool {
        return (*this)(tuple.weight()) && (*this)(tuple.terms()) && (*this)(tuple.prio());
    }

    auto operator()(StmOptimize const &stm) const -> bool {
        return std::ranges::all_of(stm.elems(),
                                   [this](auto const &elem) { return (*this)(elem.tuple()) && (*this)(elem.cond()); });
    }

    auto operator()(StmWeakConstraint const &stm) const -> bool {
        return std::ranges::all_of(stm.body(), *this) && (*this)(stm.tuple());
    }

    auto operator()(StmShow const &stm) const -> bool { return (*this)(stm.term()) && (*this)(stm.body()); }

    auto operator()(StmProject const &stm) const -> bool { return (*this)(stm.atom()) && (*this)(stm.body()); }

    auto operator()(StmExternal const &stm) const -> bool {
        return (*this)(stm.atom()) && (*this)(stm.body()) && (*this)(stm.type());
    }

    auto operator()(Edge const &edge) const -> bool { return (*this)(edge.src()) && (*this)(edge.dst()); }

    auto operator()(StmEdge const &stm) const -> bool {
        return std::ranges::all_of(stm.edges(), *this) && (*this)(stm.body());
    }

    auto operator()(StmHeuristic const &stm) const -> bool {
        return (*this)(stm.atom()) && (*this)(stm.body()) && (*this)(stm.type()) && (*this)(stm.prio()) &&
               (*this)(stm.weight());
    }

    auto operator()(StmConst const &stm) const -> bool { return (*this)(stm.value(), SyntaxCheck::is_const); }

  private:
    //! Check that the term of a symbolic literal is an atom.
    [[nodiscard]] auto check_atom_(LitSymbolic const &lit) const -> bool {
        // NOTE: the parser only creates symbolic literals for atoms but the API
        // permits arbitrary terms
        if (!is_atom(lit.term())) {
            CLINGO_REPORT_LOC(*log_, error, lit.loc()) << "atom expected";
            return false;
        }
        return true;
    }

    Logger *log_;
};

} // namespace

auto check_term(Logger &log, Term const &term) -> bool {
    return CheckSyntax{log}(term);
}

auto check_const_term(Logger &log, Term const &term) -> bool {
    return CheckSyntax{log}(term, SyntaxCheck::is_const);
}

auto check_literal(Logger &log, Lit const &lit) -> bool {
    return CheckSyntax{log}(lit, SyntaxCheck::project);
}

auto check_head_literal(Logger &log, HdLit const &lit) -> bool {
    return CheckSyntax{log}(lit);
}

auto check_body_literal(Logger &log, BdLit const &lit) -> bool {
    return CheckSyntax{log}(lit);
}

auto check_statement(Logger &log, Stm const &stm) -> bool {
    return CheckSyntax{log}(stm);
}

} // namespace CppClingo::Input

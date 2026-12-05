#include "transform.hh"

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/rewrite_context.hh>

namespace CppClingo::Input {

namespace {

//! Parser for theory terms.
class ParseTheoryTerm final : public Transformer {
  public:
    ParseTheoryTerm(Logger &log, TheoryTermParser const &parser, bool &error)
        : log_{&log}, parser_{&parser}, error_{&error} {}

  private:
    using Transformer::do_transform;

    [[nodiscard]] auto do_transform(TheoryTermFunction const &term) const -> std::optional<TheoryTerm> override {
        auto arity = std::optional<Arity>{};
        if (term.args().size() == 1) {
            arity = Arity::unary;
        } else if (term.args().size() == 2) {
            arity = Arity::binary;
        }
        if (arity && is_theory_operator(term.name().view()) &&
            !parser_->check_operator(*log_, term.name(), *arity, term.loc())) {
            *error_ = true;
        }

        return rewrite(term, a_args);
    }

    [[nodiscard]] auto do_transform(TheoryTermUnparsed const &term) const -> std::optional<TheoryTerm> override {
        // NOTE: nested terms are parsed first so that the operators in the
        // parsed term are not checked again
        auto res = rewrite(term, a_elems);
        auto parsed = parser_->parse(*log_, res ? *res : term);
        if (!parsed) {
            *error_ = true;
        }
        return parsed;
    }

    Logger *log_;
    TheoryTermParser const *parser_;
    bool *error_;
};

} // namespace

void TheoryTermParser::add(Logger &log, TheoryOpDefinition const &def) {
    auto arity = Arity::binary;
    auto assoc = Associativity::non_assoc;
    if (def.type() == TheoryOpType::binary_left) {
        assoc = Associativity::left;
    } else if (def.type() == TheoryOpType::binary_right) {
        assoc = Associativity::right;
    } else {
        arity = Arity::unary;
    }
    if (!table_.try_emplace(std::pair(SharedString(def.op()), arity), def.prio(), assoc).second) {
        CLINGO_REPORT_LOC(log, error, def.loc()) << "duplicate operator definition `" << def.op() << "`";
        has_error_ = true;
    }
}

auto TheoryTermParser::check_operator(Logger &log, String op, Arity arity, Location const &loc) const -> bool {
    if (!table_.contains(std::pair(op, arity))) {
        auto hint = std::string{};
        if (auto pos = split_(op.view(), arity)) {
            auto view = op.view();
            hint.append(" (missing space in `").append(view.substr(0, *pos)).append(" ").append(view.substr(*pos));
            hint.append("`?)");
        }
        CLINGO_REPORT_LOC(log, error, loc) << "cannot parse operator `" << op << "`" << hint;
        return false;
    }
    return true;
}

auto TheoryTermParser::defined(std::string_view op, Arity arity) const -> bool {
    return std::ranges::any_of(
        table_, [&](auto const &entry) { return entry.first.second == arity && entry.first.first->view() == op; });
}

auto TheoryTermParser::split_(std::string_view op, Arity arity) const -> std::optional<size_t> {
    for (auto pos = size_t{1}; pos < op.size(); ++pos) {
        auto lhs = op.substr(0, pos);
        // NOTE: a binary operator can also be an element separator glued to a
        // unary operator
        auto lhs_ok = arity == Arity::binary ? lhs == ";" || defined(lhs, Arity::binary) : defined(lhs, Arity::unary);
        if (lhs_ok && defined(op.substr(pos), Arity::unary)) {
            return pos;
        }
    }
    return std::nullopt;
}

auto TheoryTermParser::parse(Logger &log, TheoryTermUnparsed const &term) const -> std::optional<TheoryTerm> {
    stack_.clear();
    terms_.clear();

    auto arity = Arity::unary;
    auto valid = true;
    for (auto const &elem : term.elems()) {
        for (auto const &op : elem.ops()) {
            valid = check_operator(log, op, arity, term.loc()) && valid;

            while (arity == Arity::binary && check_(op)) {
                reduce_();
            }

            stack_.emplace_back(op, arity);
            arity = Arity::unary;
        }

        terms_.emplace_back(elem.term());
        arity = Arity::binary;
    }

    if (!valid) {
        return std::nullopt;
    }
    while (!stack_.empty()) {
        reduce_();
    }

    return std::move(terms_.back());
}

auto TheoryTermParser::priority_and_associativity_(String op) const -> std::pair<int, Associativity> {
    if (auto it = table_.find(std::pair(op, Arity::binary)); it != table_.end()) {
        return it->second;
    }
    return {0, Associativity::left};
}

auto TheoryTermParser::priority_(String op, Arity arity) const -> int {
    if (auto it = table_.find(std::pair(op, arity)); it != table_.end()) {
        return it->second.first;
    }
    return 0;
}

auto TheoryTermParser::check_(String op) const -> bool {
    if (stack_.empty()) {
        return false;
    }
    auto [priority, associativity] = priority_and_associativity_(op);
    auto previous_priority = priority_(*stack_.back().first, stack_.back().second);
    return previous_priority > priority || (previous_priority == priority && associativity == Associativity::left);
}

void TheoryTermParser::reduce_() const {
    auto b = std::move(terms_.back());
    auto loc = location(b);
    terms_.pop_back();
    auto [op, arity] = std::move(stack_.back());
    stack_.pop_back();
    if (arity == Arity::unary) {
        terms_.emplace_back(TheoryTermFunction{loc, *op, Util::make_immutable_array<TheoryTerm>(std::move(b))});
    } else {
        auto a = std::move(terms_.back());
        loc = location(a) + loc;
        terms_.pop_back();
        terms_.emplace_back(
            TheoryTermFunction{loc, *op, Util::make_immutable_array<TheoryTerm>(std::move(a), std::move(b))});
    }
}

void TheoryAtomParser::add_theory(Logger &log, StmTheory const &stm) {
    // NOTE: term parsers of earlier theory statements precede the ones added here
    auto offset = term_parsers_.size();
    Util::ordered_set<String> term_defs;
    term_defs.reserve(stm.term_defs().size());
    term_parsers_.reserve(offset + stm.term_defs().size());
    for (auto const &term_def : stm.term_defs()) {
        if (term_defs.insert(term_def.name()).second) {
            term_parsers_.emplace_back();
            for (auto const &op_def : term_def.op_defs()) {
                term_parsers_.back().add(log, op_def);
            }
        } else {
            CLINGO_REPORT_LOC(log, error, term_def.loc()) << "duplicate term definition `" << term_def.name() << "`";
            has_error_ = true;
        }
    }
    atom_table_.reserve(atom_table_.size() + stm.atom_defs().size());
    for (auto const &atom_def : stm.atom_defs()) {
        auto guard = std::optional<GuardTable>{};
        if (auto const &rhs = atom_def.rhs(); rhs) {
            if (auto it = term_defs.find(rhs->term()); it != term_defs.end()) {
                guard.emplace(SharedStringSet(rhs->ops().begin(), rhs->ops().end()),
                              offset + std::distance(term_defs.begin(), it));
            } else {
                CLINGO_REPORT_LOC(log, error, atom_def.loc()) << "term definition not found `" << rhs->term() << "`";
                has_error_ = true;
            }
        }
        if (auto it = term_defs.find(atom_def.term()); it != term_defs.end()) {
            if (!atom_table_
                     .try_emplace(std::pair{atom_def.name(), static_cast<size_t>(atom_def.arity())}, atom_def.type(),
                                  offset + std::distance(term_defs.begin(), it), std::move(guard))
                     .second) {
                CLINGO_REPORT_LOC(log, error, atom_def.loc())
                    << "duplicate atom definition `" << atom_def.name() << "/" << atom_def.arity() << "`";
                has_error_ = true;
            }
        } else {
            CLINGO_REPORT_LOC(log, error, atom_def.loc()) << "term definition not found `" << atom_def.term() << "`";
            has_error_ = true;
        }
    }
}

//! Parse the given theory atom.
template <bool has_sign>
auto TheoryAtomParser::parse(Logger &log, TheoryAtom<has_sign> const &atom, [[maybe_unused]] bool fact) const
    -> std::optional<TheoryAtom<has_sign>> {
    // NOTE: the syntax check ensures that theory atoms have valid names
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    auto [name, arity, sign] = signature(atom.name()).value();
    assert(!sign);
    auto it = atom_table_.find(std::pair{name, arity});
    if (it == atom_table_.end()) {
        CLINGO_REPORT_LOC(log, error, atom.loc()) << "atom definition not found `" << name << "/" << arity << "`";
        return std::nullopt;
    }
    auto const &[type, index, guard] = it->second;
    if constexpr (has_sign) {
        if (type == TheoryAtomType::head) {
            CLINGO_REPORT_LOC(log, error, atom.loc()) << "theory atom may only occur in head";
            return std::nullopt;
        }
        if (type == TheoryAtomType::directive) {
            CLINGO_REPORT_LOC(log, error, atom.loc()) << "theory directive may only occur as fact";
            return std::nullopt;
        }
    } else {
        if (type == TheoryAtomType::body) {
            CLINGO_REPORT_LOC(log, error, atom.loc()) << "theory atom may only occur in body";
            return std::nullopt;
        }
        if (type == TheoryAtomType::directive && !fact) {
            CLINGO_REPORT_LOC(log, error, atom.loc()) << "theory directive may only occur as fact";
            return std::nullopt;
        }
    }
    auto error = false;
    auto elems = ParseTheoryTerm{log, term_parsers_[index], error}.transform(atom.elems());
    auto rhs = std::optional<TheoryRGuard>{};
    if (atom.rhs()) {
        auto op = atom.rhs()->op();
        if (!guard) {
            CLINGO_REPORT_LOC(log, error, atom.loc())
                << "unexpected guard `" << op << "` in theory atom, `&" << name << "/" << arity << "` has no guard";
            return std::nullopt;
        }
        auto const &[guard_set, guard_index] = *guard;
        if (!guard_set.contains(op)) {
            report_guard_(log, atom.loc(), op, *guard);
            return std::nullopt;
        }
        rhs = ParseTheoryTerm{log, term_parsers_[guard_index], error}.transform(*atom.rhs());
    }
    if (error) {
        return std::nullopt;
    }
    return atom.rewrite(a_elems = std::move(elems), a_rhs = std::move(rhs)).value_or(atom);
}
template auto TheoryAtomParser::parse(Logger &, TheoryAtom<true> const &, bool) const
    -> std::optional<TheoryAtom<true>>;
template auto TheoryAtomParser::parse(Logger &, TheoryAtom<false> const &, bool) const
    -> std::optional<TheoryAtom<false>>;

void TheoryAtomParser::report_guard_(Logger &log, Location const &loc, String op, GuardTable const &guard) const {
    auto const &[guard_set, guard_index] = guard;
    auto ops = std::vector<std::string_view>{};
    ops.reserve(guard_set.size());
    for (auto const &x : guard_set) {
        ops.emplace_back(x->view());
    }
    std::ranges::sort(ops);
    // NOTE: a guard operator can be glued to a unary operator of the guard term
    auto view = op.view();
    auto hint = std::string{};
    for (auto pos = size_t{1}; pos < view.size(); ++pos) {
        if (std::ranges::find(ops, view.substr(0, pos)) != ops.end() &&
            term_parsers_[guard_index].defined(view.substr(pos), Arity::unary)) {
            hint.append(" (missing space in `").append(view.substr(0, pos)).append(" ").append(view.substr(pos));
            hint.append("`?)");
            break;
        }
    }
    CLINGO_REPORT_LOC(log, error, loc) << "unexpected guard `" << op << "` in theory atom, expected one of"
                                       << " "
                                       << Util::p_range(ops, " ",
                                                        [](auto &out, auto const &x) { out << "`" << x << "`"; })
                                       << hint;
}

auto TheoryAtomParser::has_error() const -> bool {
    for (auto const &parser : term_parsers_) {
        if (parser.has_error()) {
            return true;
        }
    }
    return has_error_;
}

} // namespace CppClingo::Input

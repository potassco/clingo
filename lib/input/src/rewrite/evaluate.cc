#include <clingo/input/print.hh>

#include <clingo/input/rewrite/analyze.hh>
#include <clingo/input/rewrite/evaluate.hh>

#include <clingo/core/logger.hh>

#include <clingo/util/graph.hh>
#include <clingo/util/result.hh>

#include <algorithm>

namespace CppClingo::Input {

namespace {

class BuildDep {
  public:
    BuildDep(Util::ordered_map<String, size_t> &map, Util::Graph &dep, size_t id) : map_{&map}, dep_{&dep}, id_{id} {}

    // protect ourselves -> no unintended overloads

    template <class T> void operator()(T const &x) const = delete;

    // term

    void operator()(Term const &term) const { std::visit(*this, term); }

    void operator()([[maybe_unused]] TermFormatString const &term) const {}

    void operator()([[maybe_unused]] Projection const &pro) const {}

    void operator()(Argument const &elem) const { std::visit(*this, elem); }

    void operator()(ArgumentTuple const &tuple) const { std::ranges::for_each(tuple.elems(), *this); }

    void operator()([[maybe_unused]] TermVariable const &term) const {}

    void operator()(TermSymbol const &term) const {
        if (term.value().type() == SymbolType::function) {
            add_(term.value().name());
        }
    }

    void operator()(TupleElement const &elem) const { std::visit(*this, elem); }

    void operator()(TermTuple const &term) const { std::ranges::for_each(term.pool(), *this); }

    void operator()(TermFunction const &term) const {
        if (is_identifier(term)) {
            add_(term.name());
        }
        std::ranges::for_each(term.pool(), *this);
    }

    void operator()(TermAbs const &term) const { std::ranges::for_each(term.pool(), *this); }

    void operator()(TermUnary const &term) const { (*this)(*term.rhs()); }

    void operator()(TermBinary const &term) const {
        (*this)(*term.lhs());
        (*this)(*term.rhs());
    }

    //! Add a dependency to the graph.
    void add_(String const &name) const {
        if (auto it = map_->find(name); it != map_->end()) {
            dep_->add_edge(id_, it->second);
        }
    }

  private:
    //! A map from constant names to indices of const statements.
    Util::ordered_map<String, size_t> *map_;
    //! The dependency graph to build.
    Util::Graph *dep_;
    //! The id of the const statement at hand.
    size_t id_;
};

class Evaluate {
  public:
    Evaluate(Logger &log, SymbolStore &store, ConstMap const &map, StmConst const *root)
        : log_{&log}, store_{&store}, map_{&map}, root_{root} {}

    // protect ourselves -> no unintended overloads

    template <class T> auto operator()(T const &x) const -> std::optional<Symbol> = delete;

    // symbols

    auto operator()(Symbol sym) const -> std::optional<Symbol> {
        if (sym.type() != SymbolType::function && sym.type() != SymbolType::tuple) {
            return sym;
        }
        auto args = sym.args();
        if (sym.type() == SymbolType::function && args.empty()) {
            auto it = map_->find(sym.name());
            if (it == map_->end()) {
                return sym;
            }
            auto const &rep = *it->second.second;
            if (sym.has_sign()) {
                return evaluate(*store_, UnaryOperator::minus, rep);
            }
            return rep;
        }
        auto res = Util::ResultVec{args};
        for (auto arg : args) {
            auto arg_eval = (*this)(arg);
            if (!arg_eval.has_value()) {
                return std::nullopt;
            }
            res.update(*arg_eval != arg ? arg_eval : std::nullopt);
        }
        if (!res.has_value()) {
            return sym;
        }
        if (sym.type() == SymbolType::tuple) {
            return store_->tup_ref(std::move(res).value());
        }
        return store_->fun_ref(sym.name(), std::move(res).value(), sym.has_sign());
    }

    // term

    auto operator()(Term const &term) const -> std::optional<Symbol> { return std::visit(*this, term); }

    auto operator()(TermFormatString const &term) const -> std::optional<Symbol> {
        auto failed = false;
        auto res = evaluate_format(*store_, term, [this, &failed](Term const &field) {
            auto val = (*this)(field);
            failed = failed || !val.has_value();
            return val;
        });
        // NOTE: failures of the fields have already been reported
        if (!res.has_value() && !failed) {
            report_(location(term), [&term](std::ostream &out) { out << term; });
        }
        return res;
    }

    auto operator()([[maybe_unused]] Projection const &pro) const -> std::optional<Symbol> { return std::nullopt; }

    auto operator()(Argument const &elem) const -> std::optional<Symbol> { return std::visit(*this, elem); }

    [[nodiscard]] auto eval_(ArgumentTuple const &tuple) const -> std::optional<std::vector<Symbol>> {
        std::vector<Symbol> args;
        args.reserve(tuple.elems().size());
        for (auto const &elem : tuple.elems()) {
            auto res = (*this)(elem);
            if (!res.has_value()) {
                return std::nullopt;
            }
            args.emplace_back(res.value());
        }
        return {std::move(args)};
    }

    auto operator()(ArgumentTuple const &tuple) const -> std::optional<Symbol> {
        auto args = eval_(tuple);
        if (!args.has_value()) {
            return std::nullopt;
        }
        return {store_->tup_ref(args.value())};
    }

    auto operator()([[maybe_unused]] TermVariable const &term) const -> std::optional<Symbol> { return std::nullopt; }

    auto operator()(TermSymbol const &term) const -> std::optional<Symbol> {
        auto res = (*this)(term.value());
        if (!res.has_value()) {
            // NOTE: only negating a constant whose value is not a number or function can fail
            report_(location(term), [&term](std::ostream &out) { out << term; });
        }
        return res;
    }

    auto operator()(TermTuple const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1) {
            return std::nullopt;
        }
        return std::visit(*this, term.pool().front());
    }

    auto operator()(TermFunction const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1 || term.external()) {
            return std::nullopt;
        }
        if (is_identifier(term)) {
            if (auto it = map_->find(term.name()); it != map_->end()) {
                return *it->second.second;
            }
        }
        auto args = eval_(term.pool().front());
        if (!args.has_value()) {
            return std::nullopt;
        }
        return store_->fun_ref(term.name(), args.value(), false);
    }

    struct ErrorContext {
        friend auto operator<<(std::ostream &out, ErrorContext const &ctx) -> std::ostream & {
            if (ctx.root != nullptr) {
                out << "\n"
                    << location(*ctx.root) << ": note: operation appears in:\n"
                    << "  " << *ctx.root << "\n";
            }
            return out;
        }
        StmConst const *root;
    };

    auto operator()(TermAbs const &term) const -> std::optional<Symbol> {
        if (term.pool().size() != 1) {
            return std::nullopt;
        }
        auto val = (*this)(term.pool().front());
        if (!val.has_value()) {
            return std::nullopt;
        }
        if (val->type() != SymbolType::number) {
            report_(location(term), [&val](std::ostream &out) { out << "|" << *val << "|"; });
            return std::nullopt;
        }
        return store_->num_ref(abs(val->num()));
    }

    auto operator()(TermUnary const &term) const -> std::optional<Symbol> {
        auto rhs = (*this)(*term.rhs());
        if (!rhs.has_value()) {
            return std::nullopt;
        }
        auto res = evaluate(*store_, term.op(), rhs.value());
        if (!res.has_value()) {
            auto const *lp = "";
            auto const *rp = "";
            if (rhs->has_sign()) {
                lp = "(";
                rp = ")";
            }
            report_(location(term), [&](std::ostream &out) { out << term.op() << lp << rhs.value() << rp; });
        }
        return res;
    }

    auto operator()(TermBinary const &term) const -> std::optional<Symbol> {
        auto lhs = (*this)(*term.lhs());
        auto rhs = (*this)(*term.rhs());
        if (term.op() == BinaryOperator::dots || !lhs.has_value() || !rhs.has_value()) {
            return std::nullopt;
        }
        auto res = evaluate(*log_, location(term), *store_, lhs.value(), term.op(), rhs.value());
        if (!res.has_value()) {
            auto const *lp = "";
            auto const *rp = "";
            if (rhs->has_sign()) {
                lp = "(";
                rp = ")";
            }
            report_(location(term),
                    [&](std::ostream &out) { out << lhs.value() << term.op() << lp << rhs.value() << rp; });
        }
        return res;
    }

  private:
    //! Report an undefined operation.
    //!
    //! Undefined operations are errors.
    template <class F> void report_(Location const &loc, F const &print) const {
        if (log_->check(MessageCode::error)) {
            auto rep = Report{*log_, MessageCode::error, loc};
            rep.out() << "operation undefined:\n  ";
            print(rep.out());
            rep.out() << ErrorContext{root_};
        }
    }

    Logger *log_;
    SymbolStore *store_;
    ConstMap const *map_;
    StmConst const *root_;
};

[[maybe_unused]] auto evaluate(Logger &log, SymbolStore &store, ConstMap const &map, StmConst const &stm)
    -> std::optional<Symbol> {
    return std::visit(Evaluate{log, store, map, &stm}, stm.value());
}

} // namespace

auto evaluate(SymbolStore &store, UnaryOperator op, Symbol rhs) -> std::optional<Symbol> {
    if (op == UnaryOperator::minus) {
        if (rhs.type() == SymbolType::number) {
            return store.num_ref(-rhs.num());
        }
        return rhs.flip_classical_sign();
    }
    if (rhs.type() == SymbolType::number) {
        return store.num_ref(~rhs.num());
    }
    return std::nullopt;
}

auto evaluate(SymbolStore &store, Symbol lhs, BinaryOperator op, Symbol rhs) -> std::optional<Symbol> {
    if (lhs.type() != SymbolType::number || rhs.type() != SymbolType::number) {
        return std::nullopt;
    }
    switch (op) {
        case BinaryOperator::dots: {
            break;
        }
        case BinaryOperator::xor_: {
            return store.num_ref(lhs.num() ^ rhs.num());
        }
        case BinaryOperator::or_: {
            return store.num_ref(lhs.num() | rhs.num());
        }
        case BinaryOperator::and_: {
            return store.num_ref(lhs.num() & rhs.num());
        }
        case BinaryOperator::plus: {
            return store.num_ref(lhs.num() + rhs.num());
        }
        case BinaryOperator::minus: {
            return store.num_ref(lhs.num() - rhs.num());
        }
        case BinaryOperator::times: {
            return store.num_ref(lhs.num() * rhs.num());
        }
        case BinaryOperator::div: {
            if (rhs.num() == 0) {
                return std::nullopt;
            }
            return store.num_ref(lhs.num() / rhs.num());
        }
        case BinaryOperator::mod: {
            if (rhs.num() == 0) {
                return std::nullopt;
            }
            return store.num_ref(lhs.num() % rhs.num());
        }
        case BinaryOperator::pow: {
            if (rhs.num() < 0) {
                return std::nullopt;
            }
            return store.num_ref(pow(lhs.num(), rhs.num()));
        }
    }
    throw std::runtime_error("cannot evaluate intervals");
}

auto is_huge_pow(Symbol lhs, BinaryOperator op, Symbol rhs) -> bool {
    return op == BinaryOperator::pow && lhs.type() == SymbolType::number && rhs.type() == SymbolType::number &&
           huge_pow(lhs.num(), rhs.num());
}

auto evaluate(Logger &log, Location const &loc, SymbolStore &store, Symbol lhs, BinaryOperator op, Symbol rhs)
    -> std::optional<Symbol> {
    if (is_huge_pow(lhs, op, rhs) && log.check(MessageCode::info)) {
        auto const *lp = lhs.num() < 0 ? "(" : "";
        auto const *rp = lhs.num() < 0 ? ")" : "";
        Report{log, MessageCode::info, loc}.out() << "computing huge power:\n  " << lp << lhs << rp << "**" << rhs;
    }
    return evaluate(store, lhs, op, rhs);
}

void evaluate_const(Logger &log, SymbolStore &store, std::vector<StmConst> const &stms, ConstMap &res) {
    bool ret = true;
    // build map
    Util::ordered_map<String, size_t> map;
    size_t id_stm = 0;
    for (auto const &stm_a : stms) {
        auto [it, ins] = map.try_emplace(stm_a.name(), id_stm);
        if (!ins) {
            auto const &stm_b = stms[it->second];
            if (stm_b.type() < stm_a.type()) {
                it.value() = id_stm;
            } else if (stm_b.type() == stm_a.type()) {
                ret = false;
                CLINGO_REPORT_LOC(log, error, location(stm_a))
                    << "redefinition of constant:\n"
                    << "  " << stm_a << "\n"
                    << location(stm_b) << ": note: redefinition of constant:\n"
                    << "  " << stm_b << "\n";
            }
        }
        ++id_stm;
    }
    // build dependency graph
    Util::Graph dep;
    dep.ensure_size(id_stm);
    for (auto const &[name, id] : map) {
        BuildDep{map, dep, id}(stms[id].value());
    }
    // evaluate const statements
    dep.tarjan([&log, &store, &stms, &map, &res, &ret, &dep](auto const &scc) {
        if (scc.size() == 1 && !dep.has_loop(scc.front())) {
            auto const &stm = stms[scc.front()];
            if (map.find(stm.name())->second == scc.front()) {
                auto value = evaluate(log, store, res, stm);
                if (!value) {
                    // NOTE: the reason has already been reported
                    ret = false;
                } else {
                    auto [it, ins] = res.try_emplace(SharedString(stm.name()), stm, *value);
                    if (!ins) {
                        if (it->second.first.type() < stm.type()) {
                            it.value() = std::pair(stm, SharedSymbol(*value));
                        } else if (it->second.first.type() == stm.type()) {
                            CLINGO_REPORT_LOC(log, error, location(stm))
                                << "redefinition of constant:\n"
                                << "  " << stm << "\n"
                                << location(it->second.first) << ": note: redefinition of constant:\n"
                                << "  " << it->second.first << "\n";
                            ret = false;
                        }
                    }
                }
            }
        } else {
            bool first = true;
            std::ostringstream oss;
            for (auto id_stm : scc) {
                auto &stm = stms[id_stm];
                oss << location(stm);
                if (first) {
                    oss << ": " << log.message_prefix(MessageCode::error) << ": cyclic constant definition:\n";
                    first = false;
                } else {
                    oss << ": note: cyclic constant definition:\n";
                }
                oss << "  " << stms[id_stm] << "\n";
            }
            CLINGO_REPORT_STR(log, error, oss.str());
            ret = false;
        }
    });
    if (!ret) {
        throw std::runtime_error("evaluation of const statements failed");
    }
}

auto evaluate(Logger &log, SymbolStore &store, ConstMap const &map, Term const &term) -> std::optional<Symbol> {
    return std::visit(Evaluate{log, store, map, nullptr}, term);
}

} // namespace CppClingo::Input

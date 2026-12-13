#include <clingo/ground/theory_term.hh>

namespace CppClingo::Ground {

// definition of TheoryTermSymbol

void TheoryTermSymbol::do_vars([[maybe_unused]] VariableSet &vars) const {
}

void TheoryTermSymbol::do_print(std::ostream &out) const {
    out << *sym_;
}

auto TheoryTermSymbol::do_output([[maybe_unused]] EvalContext const &ctx, OutputTheory &out) const -> size_t {
    return out.sym(*sym_);
}

// definition of TheoryTermVariable

void TheoryTermVariable::do_vars([[maybe_unused]] VariableSet &vars) const {
    vars.emplace(var_);
}

void TheoryTermVariable::do_print(std::ostream &out) const {
    out << "X_" << var_;
}

auto TheoryTermVariable::do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t {
    assert(ctx.ass()[var_]);
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    return out.sym(*ctx.ass()[var_]);
}

// definition of TheoryTermTuple

void TheoryTermTuple::do_vars(VariableSet &vars) const {
    for (auto const &arg : args_) {
        arg->vars(vars);
    }
}

void TheoryTermTuple::do_print(std::ostream &out) const {
    out << "(" << Util::p_range(args_, [](auto &out, auto const &x) { out << *x; }) << (args_.size() == 1 ? ",)" : ")");
}

auto TheoryTermTuple::do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t {
    auto args = std::vector<size_t>{};
    args.reserve(args_.size());
    for (auto const &arg : args_) {
        args.emplace_back(arg->output(ctx, out));
    }
    return out.tup(type_, args);
}

// definition of TheoryTermFunction

void TheoryTermFunction::do_vars(VariableSet &vars) const {
    for (auto const &arg : args_) {
        arg->vars(vars);
    }
}

void TheoryTermFunction::do_print(std::ostream &out) const {
    out << *name_;
    if (!args_.empty()) {
        out << "(" << Util::p_range(args_, [](auto &out, auto const &x) { out << *x; }) << ")";
    }
}

auto TheoryTermFunction::do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t {
    auto args = std::vector<size_t>{};
    args.reserve(args_.size());
    for (auto const &arg : args_) {
        args.emplace_back(arg->output(ctx, out));
    }
    return out.fun(*name_, args);
}

} // namespace CppClingo::Ground

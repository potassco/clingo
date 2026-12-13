#pragma once

#include <clingo/ground/instantiator.hh>
#include <clingo/ground/term.hh>

#include <clingo/core/core.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

namespace CppClingo::Ground {

//! @addtogroup ground_theory
//! @{

class TheoryTerm;
//! A unique pointer to a theory term.
using UTheoryTerm = std::unique_ptr<TheoryTerm>;
//! A vector of theory terms.
using UTheoryTermVec = std::vector<UTheoryTerm>;

//! The TheoryTerm interface.
class TheoryTerm {
  public:
    //! Destructor.
    virtual ~TheoryTerm() = default;
    //! Collect all variables in the term.
    void vars(VariableSet &vars) const { do_vars(vars); }

    //! Collect all variables in the term.
    [[nodiscard]] auto vars() const -> VariableSet {
        VariableSet set;
        vars(set);
        return set;
    }

    //! Output the term.
    auto output(EvalContext const &ctx, OutputTheory &out) const -> size_t { return do_output(ctx, out); }

    //! Print the term.
    friend auto operator<<(std::ostream &out, TheoryTerm const &term) -> std::ostream & {
        term.do_print(out);
        return out;
    }

  private:
    virtual void do_vars(VariableSet &vars) const = 0;
    virtual void do_print(std::ostream &out) const = 0;
    virtual auto do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t = 0;
};

//! A symbolic theory term.
class TheoryTermSymbol : public TheoryTerm {
  public:
    //! Construct a theory symbol.
    explicit TheoryTermSymbol(Symbol sym) : sym_{sym} {}

  private:
    void do_vars(VariableSet &vars) const override;
    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t override;

    SharedSymbol sym_;
};

//! A variable theory term.
class TheoryTermVariable : public TheoryTerm {
  public:
    //! Construct a theory variable.
    explicit TheoryTermVariable(size_t var) : var_{var} {}

  private:
    void do_vars(VariableSet &vars) const override;
    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t override;

    size_t var_;
};

//! A tuple (set or list) theory term.
class TheoryTermTuple : public TheoryTerm {
  public:
    //! Construct a theory tuple/set/list.
    TheoryTermTuple(TheoryTermTupleType type, UTheoryTermVec args) : type_{type}, args_{std::move(args)} {}

  private:
    void do_vars(VariableSet &vars) const override;
    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t override;

    TheoryTermTupleType type_;
    UTheoryTermVec args_;
};

//! A function theory term.
class TheoryTermFunction : public TheoryTerm {
  public:
    //! Construct a theory function.
    TheoryTermFunction(String name, UTheoryTermVec args) : name_{name}, args_{std::move(args)} {}

  private:
    void do_vars(VariableSet &vars) const override;
    void do_print(std::ostream &out) const override;
    auto do_output(EvalContext const &ctx, OutputTheory &out) const -> size_t override;

    SharedString name_;
    UTheoryTermVec args_;
};

//! @}

} // namespace CppClingo::Ground

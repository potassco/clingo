#pragma once

#include <clingo/core.hh>
#include <clingo/symbol.hh>

#include <clingo/backend.h>

#include <cassert>

namespace Clingo {

//! @example backend.cc
//! The example shows how to use the backend to extend a grounded program.
//!
//! This is the C++ version of @ref backend.c and produces the same output.
//!
//! ## Code ##

//! @addtogroup cpp_backend
//! @{

//! Enumeration of available theory sequence types.
enum class TheorySequenceType : clingo_theory_sequence_type_t // NOLINT
{
    //! Theory tuples "(t1,...,tn)".
    tuple = clingo_theory_sequence_type_tuple,
    //! Theory sets "{t1,...,tn}".
    set = clingo_theory_sequence_type_set,
    //! Theory lists "[t1,...,tn]".
    list = clingo_theory_sequence_type_list,
};

//! Theory backend to build theory atoms.
class TheoryBackend {
  public:
    //! Add a numeric theory term.
    //!
    //! @param number the value of the term
    //! @return the resulting term id
    [[nodiscard]] auto number(int number) const -> ProgramId {
        return Detail::call<clingo_backend_theory_term_number>(backend_.get(), number);
    }

    //! Add a string theory term.
    //!
    //! Includes constants as well as quoted strings.
    //!
    //! @param string the value of the term
    //! @return the resulting term id
    [[nodiscard]] auto string(std::string_view string) const -> ProgramId {
        return Detail::call<clingo_backend_theory_term_string>(backend_.get(), string.data(), string.size());
    }

    //! Convert the given symbol into a theory term.
    //!
    //! @param symbol the symbol to convert
    //! @return the resulting term id
    [[nodiscard]] auto symbol(Symbol const &symbol) const -> ProgramId {
        return Detail::call<clingo_backend_theory_term_symbol>(backend_.get(), c_cast(symbol));
    }

    //! Add a theory term sequence.
    //!
    //! @param type the type of the sequence
    //! @param elements the elements of the sequence
    //! @return the resulting term id
    [[nodiscard]] auto sequence(TheorySequenceType type, ProgramIdSpan elements) const -> ProgramId {
        return Detail::call<clingo_backend_theory_term_sequence>(
            backend_.get(), static_cast<clingo_theory_sequence_type_t>(type), elements.data(), elements.size());
    }

    //! Add a theory function.
    //!
    //! @param name the name of the function
    //! @param elements the arguments of the function
    //! @return the resulting term id
    [[nodiscard]] auto function(std::string_view name, ProgramIdSpan elements) const -> ProgramId {
        return Detail::call<clingo_backend_theory_term_function>(backend_.get(), name.data(), name.size(),
                                                                 elements.data(), elements.size());
    }

    //! Add a theory element.
    //!
    //! @param tuple the theory term tuple of the element
    //! @param condition the program literals forming the condition
    //! @return the resulting element id
    [[nodiscard]] auto element(ProgramIdSpan tuple, ProgramLiteralSpan condition) const -> ProgramId {
        return Detail::call<clingo_backend_theory_element>(backend_.get(), tuple.data(), tuple.size(), condition.data(),
                                                           condition.size());
    }

    //! Add a theory atom.
    //!
    //! If an equivalent theory atom already exists, the function returns its
    //! associated program atom. If no equivalent theory atom exists and the
    //! provided program atom is engaged, a new theory atom is created using
    //! this program atom, and the function returns it. If the provided program
    //! atom is not engaged, a new theory atom is created and assigned a fresh
    //! program atom, and the function returns the newly created program atom.
    //!
    //! @param atom an optional program atom to assign
    //! @param name the symbol representing the name of the atom
    //! @param elements the theory elements of the atom
    //! @param guard the optional guard of the atom
    //! @return the resulting term id
    [[nodiscard]] auto atom(std::optional<ProgramAtom> atom, Symbol const &name, ProgramIdSpan elements = {},
                            std::optional<std::pair<std::string_view, ProgramId>> const &guard = std::nullopt) const
        -> ProgramAtom {
        auto op = clingo_string_t{guard ? guard->first.data() : nullptr, guard ? guard->first.size() : 0};
        return Detail::call<clingo_backend_theory_atom>(backend_.get(), c_cast(name), elements.data(), elements.size(),
                                                        guard ? &op : nullptr, guard ? guard->second : 0,
                                                        atom ? &*atom : nullptr);
    }

  private:
    friend class ProgramBackend;

    class Ptr {
      public:
        Ptr() = default;
        explicit Ptr(clingo_backend_t *backend) : ptr_{backend} {}
        Ptr(Ptr const &other) = delete;
        Ptr(Ptr &&other) noexcept : ptr_{std::exchange(other.ptr_, nullptr)} {}
        auto operator=(Ptr const &other) -> Ptr & = delete;
        auto operator=(Ptr &&other) noexcept -> Ptr & {
            std::swap(ptr_, other.ptr_);
            return *this;
        }
        ~Ptr() noexcept { clingo_backend_free(ptr_); }

        [[nodiscard]] auto get() const -> clingo_backend_t * { return ptr_; }
        void close() const { Detail::handle_error(clingo_backend_close(ptr_)); }

      private:
        clingo_backend_t *ptr_ = nullptr;
    };

    explicit TheoryBackend(clingo_backend_t *backend) : backend_{backend} {}

    ~TheoryBackend() = default;

    Ptr backend_;
};

//! Program backend to add atoms and statements.
//!
//! The program backend must not be stored. It has to be closed with close()
//! before the control object is used again. Its destructor does not close
//! it.
class ProgramBackend : private TheoryBackend {
  public:
    //! Construct a program backend from its C representation.
    //!
    //! For internal use.
    //!
    //! @param backend the C backend
    explicit ProgramBackend(clingo_backend_t *backend) : TheoryBackend{backend} {}

    //! Finalize the backend.
    //!
    //! After closing the backend, it must no longer be used. Closing an
    //! already closed backend has no effect.
    //!
    //! If the backend is destroyed without closing it, the added statements
    //! remain in the program but grounding is not finalized. The grounder does
    //! not know about added facts and added atoms do not appear in models.
    void close() const { backend_.close(); }

    //! Create a fresh program atom.
    //!
    //! If a symbol is given, the corresponding atom is returned or a fresh one
    //! created. If no symbol is given, a fresh program atom is returned.
    //!
    //! @param symbol the symbol of the program atom
    //! @return the program atom
    [[nodiscard]] auto atom(std::optional<Symbol> symbol) const -> ProgramAtom {
        return Detail::call<clingo_backend_add_atom>(backend_.get(), symbol ? c_cast(&symbol.value()) : nullptr);
    }

    //! Add a choice or disjunctive ground rule.
    //!
    //! @param head the head atoms
    //! @param body the body literals
    //! @param choice whether the head is a choice or disjunction
    void rule(ProgramAtomSpan head, ProgramLiteralSpan body = {}, bool choice = false) const {
        Detail::handle_error(
            clingo_backend_rule(backend_.get(), choice, head.data(), head.size(), body.data(), body.size()));
    }

    //! Add a ground weight rule to the program.
    //!
    //! The weights must not be negative. With a lower bound that is not
    //! positive, the body is trivially satisfied.
    //!
    //! @param head the head atoms
    //! @param lower the lower bound
    //! @param body the weighted body literals
    //! @param choice whether the head is a choice or disjunction
    void weight_rule(ProgramAtomSpan head, Weight lower, WeightedLiteralSpan body, bool choice = false) const {
        Detail::handle_error(clingo_backend_weight_rule(backend_.get(), choice, head.data(), head.size(), lower,
                                                        body.data(), body.size()));
    }

    //! Add a minimize constraint to the program.
    //!
    //! The weights must be greater than the smallest representable weight.
    //!
    //! @param literals the weighted literals
    //! @param priority the priority of the constraint
    void minimize(WeightedLiteralSpan literals, Weight priority = 0) const {
        Detail::handle_error(clingo_backend_minimize(backend_.get(), priority, literals.data(), literals.size()));
    }

    //! Add a project directive to the program.
    //!
    //! @param atoms the atoms to project
    void project(ProgramAtomSpan atoms) const {
        Detail::handle_error(clingo_backend_project(backend_.get(), atoms.data(), atoms.size()));
    }

    //! Add an external directive to the program.
    //!
    //! @param atom the external atom
    //! @param type the type of the external atom
    void external(ProgramAtom atom, ExternalType type) const {
        Detail::handle_error(clingo_backend_external(backend_.get(), atom, static_cast<clingo_external_type_t>(type)));
    }

    //! Add assumptions to the program.
    //!
    //! @param literals the literals to assume
    void assume(ProgramLiteralSpan literals) const {
        Detail::handle_error(clingo_backend_assume(backend_.get(), literals.data(), literals.size()));
    }

    //! Add a heuristic directive to the program.
    //!
    //! @param atom the target atom
    //! @param type the type of the heuristic modification
    //! @param weight the heuristic weight
    //! @param priority the heuristic priority
    //! @param condition the condition under which to apply the heuristic modification
    void heuristic(ProgramAtom atom, HeuristicType type, int weight, unsigned priority = 0,
                   ProgramLiteralSpan condition = {}) const {
        Detail::handle_error(clingo_backend_heuristic(backend_.get(), atom, static_cast<clingo_heuristic_type_t>(type),
                                                      weight, priority, condition.data(), condition.size()));
    }

    //! Add an edge directive.
    //!
    //! @param node_u the start vertex of the edge
    //! @param node_v the end vertex of the edge
    //! @param condition the condition under which the edge is part of the graph
    void edge(int node_u, int node_v, ProgramLiteralSpan condition) const {
        Detail::handle_error(
            clingo_backend_acyc_edge(backend_.get(), node_u, node_v, condition.data(), condition.size()));
    }

    //! Get the associated theory backend.
    //!
    //! @return the backend
    [[nodiscard]] auto theory() const -> TheoryBackend const & { return *this; }
};

//! @}

} // namespace Clingo

#pragma once

#include <clingo/control/fwd.hh>

#include <clingo/ground/base.hh>

#include <clingo/core/backend.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/ordered_map.hh>

#include <potassco/theory_data.h>

#include <cstddef>
#include <functional>
#include <stdexcept>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

//! Map from symbols to show term ids.
class TermBaseMap {
  public:
    //! The container storing the mapping (internal).
    using Map = Util::ordered_map<SharedSymbol, prg_id_t>;

    //! Add a new symbol to the map.
    //!
    //! The given function is used to generate an id if the symbol is not
    //! contained in the map yet. If it throws, the map is unchanged.
    //!
    //! @param sym the symbol
    //! @param fun the id generator
    //! @return the existing or new id
    template <class F> auto add(Symbol sym, F &&fun) -> prg_id_t {
        if (auto it = map_.find(sym); it != map_.end()) {
            return it.value();
        }
        auto id = std::invoke(std::forward<F>(fun));
        map_.emplace(sym, id);
        return id;
    }

    //! Add a symbol with the given id.
    //!
    //! Throws a runtime error if the symbol already has an id.
    //!
    //! @param sym the symbol
    //! @param id the id
    void add(Symbol sym, prg_id_t id) {
        if (!map_.emplace(sym, id).second) {
            throw std::runtime_error("term already has an id");
        }
    }

    //! Get the id at the given index.
    //!
    //! @param i the index
    //! @return the term id
    [[nodiscard]] auto term_id(size_t i) const -> prg_id_t {
        if (i < size()) {
            return map_.nth(i).value();
        }
        throw std::range_error{"index out of range"};
    }

    //! Get the symbol at the given index.
    //!
    //! @param i the index
    //! @return the symbol
    [[nodiscard]] auto symbol(size_t i) const -> Symbol {
        if (i < size()) {
            return *map_.nth(i).key();
        }
        throw std::range_error{"index out of range"};
    }

    //! Get the index of the symbol.
    //!
    //! This resulting index can be used to obtain the symbol and its id. The
    //! index itself is not the id of the symbol. If the symbol is not
    //! contained, the size of the map is returned.
    //!
    //! @param sym the symbol
    //! @return the index
    [[nodiscard]] auto index(Symbol sym) const -> size_t { return map_.find(sym) - map_.begin(); }

    //! Get the number of mapped symbols.
    //!
    //! @return the number of mapped symbols
    [[nodiscard]] auto size() const -> size_t { return map_.size(); }

    //! Get an iterator over the symbol id pairs in the map pointing to the
    //! beginning of the sequence.
    //!
    //! @return the iterator
    [[nodiscard]] auto begin() const -> Map::const_iterator { return map_.cbegin(); }

    //! Get an iterator over the symbol id pairs in the map pointing to the end
    //! of the sequence.
    //!
    //! @return the iterator
    [[nodiscard]] auto end() const -> Map::const_iterator { return map_.cend(); }

  private:
    Map map_;
};

//! Interface providing the necessary data to inspect atom, term, and theory bases.
class BaseView {
  public:
    //! The default destructor.
    virtual ~BaseView() = default;
    //! Get a reference to the underlying atom bases.
    [[nodiscard]] auto bases() const -> Ground::Bases const & { return do_bases(); }
    //! Get a reference to the underlying term bases.
    [[nodiscard]] auto term_base() const -> TermBaseMap const & { return do_term_base(); }
    //! Get the program passed to clasp.
    //!
    //! @return the program or nullptr if the program is converted instead of
    //! solved
    [[nodiscard]] auto clasp_program() const -> Clasp::Asp::LogicProgram const * { return do_clasp_program(); }
    //! Get the theory data of the program passed to clasp.
    //!
    //! @return the theory data, which is empty if the program is converted
    //! instead of solved
    [[nodiscard]] auto clasp_theory() const -> Potassco::TheoryData const &;
    //! Check whether the given atom is a fact.
    //!
    //! The answer is one-sided: false means that the atom is not known to be
    //! a fact. An atom is known to be a fact if the solver's program defines it
    //! as a fact or the solver derived it at the top level. The latter is only
    //! taken into account once the solver has seen the atom, while no search
    //! is active, and if the last search neither failed nor was interrupted.
    //! If the program is converted instead of solved, no atom is known to be a
    //! fact.
    //!
    //! @param atom the program atom
    //! @return whether the atom is known to be a fact
    [[nodiscard]] auto is_fact(prg_lit_t atom) const -> bool { return do_is_fact(atom); }
    //! Check whether the given atom has been shown.
    //!
    //! An atom is shown once a show directive for it has been grounded. If
    //! the program is converted instead of solved, no atom is shown.
    //!
    //! @param atom the program atom
    //! @return whether the atom is shown
    [[nodiscard]] auto is_shown(prg_lit_t atom) const -> bool { return do_is_shown(atom); }
    //! Check whether the given atom is subject to projection.
    //!
    //! An atom is projected once a project directive for it has been
    //! grounded, until projections are discarded. If the program is converted
    //! instead of solved, no atom is projected.
    //!
    //! @param atom the program atom
    //! @return whether the atom is projected
    [[nodiscard]] auto is_projected(prg_lit_t atom) const -> bool { return do_is_projected(atom); }

  private:
    [[nodiscard]] virtual auto do_bases() const -> Ground::Bases const & = 0;
    [[nodiscard]] virtual auto do_term_base() const -> TermBaseMap const & = 0;
    [[nodiscard]] virtual auto do_clasp_program() const -> Clasp::Asp::LogicProgram const * = 0;
    [[nodiscard]] virtual auto do_is_fact(prg_lit_t atom) const -> bool = 0;
    [[nodiscard]] virtual auto do_is_shown(prg_lit_t atom) const -> bool = 0;
    [[nodiscard]] virtual auto do_is_projected(prg_lit_t atom) const -> bool = 0;
};

//! Simple control class to add clauses while enumerating models.
class SolveControl : public BaseView {
  public:
    //! Add a clause over the given literal.
    void add_clause(PrgLitSpan lits) { do_add_clause(lits); }

  private:
    virtual void do_add_clause(PrgLitSpan lits) = 0;
};

//! @}

} // namespace CppClingo::Control

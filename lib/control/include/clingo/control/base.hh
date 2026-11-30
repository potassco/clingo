#pragma once

#include <clingo/control/fwd.hh>

#include <clingo/ground/base.hh>

#include <clingo/core/backend.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/ordered_map.hh>

#include <potassco/theory_data.h>

#include <clasp/claspfwd.h>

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
    //! contained in the map yet.
    //!
    //! @param sym the symbol
    //! @param fun the id generator
    //! @return the existing or new id
    template <class F> auto add(Symbol sym, F &&fun) -> prg_id_t {
        auto [it, ins] = map_.emplace(sym, 0);
        if (ins) {
            it.value() = std::invoke(std::forward<F>(fun));
        }
        return it.value();
    }

    //! Add a symbol with the given id.
    //!
    //! Throws a runtime error if such an id already exists.
    //!
    //! @param sym the symbol
    //! @param id the id
    void add(Symbol sym, prg_id_t id) {
        if (!map_.emplace(sym, id).second) {
            throw std::runtime_error("collision of term ids");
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
    //! index itself is not the id of the symbol.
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
    Util::ordered_map<SharedSymbol, prg_id_t> map_;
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
    //! Get a reference to the underlying facade.
    [[nodiscard]] auto clasp_program() const -> Clasp::Asp::LogicProgram const & { return do_clasp_program(); }
    //! Get a reference to the underlying facade.
    [[nodiscard]] auto clasp_theory() const -> Potassco::TheoryData const &;

  private:
    [[nodiscard]] virtual auto do_bases() const -> Ground::Bases const & = 0;
    [[nodiscard]] virtual auto do_term_base() const -> TermBaseMap const & = 0;
    [[nodiscard]] virtual auto do_clasp_program() const -> Clasp::Asp::LogicProgram const & = 0;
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

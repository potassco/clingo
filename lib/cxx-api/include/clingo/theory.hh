#pragma once

#include <clingo/app.hh>
#include <clingo/ast.hh>
#include <clingo/control.hh>
#include <clingo/core.hh>
#include <clingo/solve.hh>
#include <clingo/stats.hh>
#include <clingo/symbol.hh>

#include <clingo/theory.h>

#include <iterator>
#include <stdexcept>
#include <variant>

namespace Clingo {

//! @example theory.cc
//! The example shows a partial theory implementation.
//!
//! This is the C++ version of @ref theory.c and produces the same output.
//!
//! ## Code ##

//! @addtogroup cpp_theory
//! @{

namespace Detail {

//! Get a callback of a theory throwing a std::logic_error if it is missing.
template <class F> auto theory_callback(F *callback) -> F * {
    if (callback == nullptr) {
        throw std::logic_error{"function not supported by theory"};
    }
    return callback;
}

} // namespace Detail

//! Class to represent a theory assignment.
class TheoryAssignment {
  public:
    //! Sentinel type for the end of the theory assignment.
    struct sentinel {};
    //! Iterator type for the theory assignment.
    class iterator {
      public:
        //! The iterator category.
        using iterator_category = std::input_iterator_tag;
        //! The value type of the iterator, which is a pair of a symbol and its value.
        using value_type = std::pair<Symbol, std::variant<int, double, Symbol>>;
        //! The difference type of the iterator.
        using difference_type = std::ptrdiff_t;
        //! The pointer type of the iterator.
        using pointer = value_type *;
        //! The reference type of the iterator.
        using reference = value_type &;

        //! Constructor for the iterator.
        //!
        //! @param assignment the theory assignment to iterate over
        explicit iterator(TheoryAssignment const &assignment) : assignment_{&assignment} { advance(); }

        //! The default constructor for the iterator.
        //!
        //! For interface completeness, should not be used.
        iterator() = default;

        //! Get the current value of the iterator.
        //!
        //! @return the current value of the iterator
        auto operator*() const -> reference { return current_; }

        //! Increment the iterator to the next value.
        //!
        //! @return a reference to self
        auto operator++() -> iterator & {
            advance();
            return *this;
        }

        //! Increment the iterator to the next value (postfix).
        //!
        //! @return a copy of the iterator before incrementing it
        auto operator++(int) -> iterator { return std::exchange(*this, ++iterator(*this)); }

        //! Check whether there are still values in the assignment.
        //!
        //! @param a the iterator to compare
        //! @param b the sentinel
        //! @return whether the iterator is equal to the sentinel
        friend auto operator==(iterator const &a, [[maybe_unused]] sentinel const &b) -> bool { return !a.has_value_; }

      private:
        void advance() {
            auto *next = Detail::theory_callback(assignment_->theory_->assignment_next);
            Detail::handle_error(
                next(assignment_->theory_->self, assignment_->thread_id_, &init_, &index_, &has_value_));
            if (has_value_) {
                current_ = assignment_->at(index_);
            }
        }

        mutable value_type current_;
        TheoryAssignment const *assignment_ = nullptr;
        size_t index_ = 0;
        bool init_ = true;
        bool has_value_ = true;
    };
    static_assert(std::input_iterator<iterator>);
    static_assert(std::sentinel_for<sentinel, iterator>);

    //! Construct a theory assignment from its C representation and a thread id.
    //!
    //! For internal use.
    //!
    //! @param theory the C theory representation
    //! @param thread_id the thread id for which to get the assignment
    explicit TheoryAssignment(clingo_theory_t const *theory, uint32_t thread_id)
        : theory_{theory}, thread_id_{thread_id} {}

    //! Lookup a symbol in the theory assignment.
    //!
    //! @param sym the symbol to look up
    //! @return the index of the symbol if found, or std::nullopt if not found
    [[nodiscard]] auto lookup(Symbol const &sym) const -> std::optional<size_t> {
        bool found = false;
        size_t index = 0;
        auto *lookup_symbol = Detail::theory_callback(theory_->lookup_symbol);
        Detail::handle_error(lookup_symbol(theory_->self, c_cast(sym), &index, &found));
        return found ? std::optional{index} : std::nullopt;
    }

    //! Get the symbol value pair at the given index in the theory assignment.
    //!
    //! @param index the index of the value to get
    //! @return the symbol and its value at the given index
    [[nodiscard]] auto at(size_t index) const -> std::pair<Symbol, std::variant<int, double, Symbol>> {
        clingo_symbol_t symbol = 0;
        clingo_theory_value_t value;
        bool found = false;
        auto *get_value = Detail::theory_callback(theory_->assignment_get_value);
        Detail::handle_error(get_value(theory_->self, thread_id_, index, &symbol, &value, &found));
        auto sym = Clingo::Symbol{symbol, false};
        if (!found) {
            throw std::out_of_range{"invalid index"};
        }
        switch (value.type) {
            case clingo_theory_value_type_int: {
                return {std::move(sym), value.int_number}; // NOLINT
                break;
            }
            case clingo_theory_value_type_double: {
                return {std::move(sym), value.double_number}; // NOLINT
                break;
            }
            case clingo_theory_value_type_symbol: {
                return {std::move(sym), Symbol{value.symbol, false}}; // NOLINT
                break;
            }
            default: {
                throw std::logic_error{"invalid symbol type"};
            }
        }
    }

    //! Get an iterator pointing to the first element of the theory assignment.
    //!
    //! @return an iterator to the first element
    [[nodiscard]] auto begin() const -> iterator { return iterator{*this}; }
    //! Get sentinel marking the end of the theory assignment.
    //!
    //! @return a sentinel marking the end of the theory assignment
    [[nodiscard]] static auto end() -> sentinel { return {}; }

  private:
    clingo_theory_t const *theory_;
    uint32_t thread_id_;
};

//! Theory class to represent a theory in Clingo.
class Theory {
  public:
    //! Constructor for the Theory class.
    //!
    //! @param lib the library to store symbols
    //! @param create the function to create the theory
    Theory(Library const &lib, bool (*create)(clingo_lib_t *lib, clingo_theory_t *theory)) {
        Detail::handle_error(create(c_cast(lib), &theory_));
    }

    //! Get the underlying C representation of the theory.
    //! @param x the theory to cast
    //! @return the C representation of the theory
    friend auto c_cast(Theory const &x) -> clingo_theory_t const * { return &x.theory_; }

    //! Disable copy and move operations for the Theory class.
    Theory(Theory &&other) = delete;
    //! Disable copy and move operations for the Theory class.
    auto operator=(Theory &&other) -> Theory & = delete;

    //! Destructor for the Theory class.
    ~Theory() {
        if (theory_.destroy != nullptr) {
            theory_.destroy(theory_.self);
        }
    }

    //! Get the name of the theory.
    //!
    //! @return the name of the theory
    [[nodiscard]] auto name() const -> std::string_view {
        clingo_string_t name{};
        Detail::handle_error(
            Detail::theory_callback(theory_.info)(theory_.self, &name, nullptr, nullptr, nullptr, nullptr));
        return std::string_view{name.data, name.size};
    }

    //! Get the version of the theory.
    //!
    //! @return the version of the theory as a tuple of (major, minor, revision)
    [[nodiscard]] auto version() const -> std::tuple<int, int, int> {
        int major = 0;
        int minor = 0;
        int revision = 0;
        Detail::handle_error(
            Detail::theory_callback(theory_.info)(theory_.self, nullptr, &major, &minor, &revision, nullptr));
        return {major, minor, revision};
    }

    //! Get the commit hash of the theory.
    //!
    //! @return the commit hash of the theory
    [[nodiscard]] auto commit_hash() const -> std::string_view {
        clingo_string_t hash{};
        Detail::handle_error(
            Detail::theory_callback(theory_.info)(theory_.self, nullptr, nullptr, nullptr, nullptr, &hash));
        return std::string_view{hash.data, hash.size};
    }

    //! Prepare the theory for solving.
    //!
    //! Must be called before solve calls unless the theory is passed to
    //! Control::main().
    //!
    //! @param ctl the control object to prepare the theory with
    void prepare(Control const &ctl) const {
        if (theory_.prepare != nullptr) {
            Detail::handle_error(theory_.prepare(theory_.self, c_cast(ctl)));
        }
    }

    //! Rewrite the given AST node using the theory's rewrite function.
    //!
    //! Rewritten asts are passed to the given function.
    //!
    //! @param stm the AST node to rewrite
    //! @param fun the function to call with the rewritten AST nodes
    template <class F> void rewrite(AST::Node const &stm, F fun) const {
        if (theory_.rewrite_ast == nullptr) {
            std::invoke(fun, stm);
            return;
        }
        constexpr auto add = [](clingo_ast_t *stm, void *data) -> bool {
            CLINGO_TRY {
                auto *fun = static_cast<F *>(data);
                std::invoke<F &>(*fun, AST::Node{stm, true});
            }
            CLINGO_CATCH;
        };
        Detail::handle_error(theory_.rewrite_ast(theory_.self, c_cast(stm), +add, static_cast<void *>(&fun)));
    }

    //! Rewrite the given program using the theory's rewrite function.
    //!
    //! @param lib the library to store symbols
    //! @param ctl the control object to add statements to
    //! @param str the string to parse and rewrite
    void rewrite(Library const &lib, Control const &ctl, std::string_view str) const {
        auto prg = AST::Program{lib};
        AST::parse(
            lib, str, [&](AST::Node const &stm) { rewrite(stm, [&](AST::Node const &stm) { prg.add(stm); }); }, &ctl);
        ctl.join(prg);
    }

    //! Rewrite the programs in the files using the theory's rewrite function.
    //!
    //! @param lib the library to store symbols
    //! @param ctl the control object to add statements to
    //! @param files the files to parse and rewrite
    void rewrite(Library const &lib, Control const &ctl, StringSpan files) const {
        auto prg = AST::Program{lib};
        AST::parse(
            lib, files, [&](AST::Node const &stm) { rewrite(stm, [&](AST::Node const &stm) { prg.add(stm); }); }, &ctl);
        ctl.join(prg);
    }

    //! Get the theory assignment for the given thread id.
    //!
    //! @param thread_id the thread id for which to get the assignment
    //! @return the theory assignment for the given thread id
    [[nodiscard]] auto assignment(uint32_t thread_id) const -> TheoryAssignment {
        return TheoryAssignment{&theory_, thread_id};
    }

    //! Incorporate statistics from the theory into the solver's statistics.
    //!
    //! @param step the statistics of the current step
    //! @param accu the accumulated statistics
    void stats(Stats step, [[maybe_unused]] Stats accu) const {
        if (theory_.on_stats != nullptr) {
            Detail::handle_error(theory_.on_stats(theory_.self, c_cast(step)));
        }
    }

    //! Incorporate theory symbols into the model.
    //! @param model the model to extend with theory symbols
    void model(Model model) const {
        if (theory_.on_model != nullptr) {
            Detail::handle_error(theory_.on_model(theory_.self, c_cast(model)));
        }
    }

    //! Register the theory with the control object.
    //!
    //! This gives a theory the possibility to register propagators. Hence, it
    //! must be called before grounding and solving.
    //!
    //! @param ctl the control object to register the theory with
    void register_theory(Control const &ctl) const {
        if (theory_.register_theory != nullptr) {
            Detail::handle_error(theory_.register_theory(theory_.self, c_cast(ctl)));
        }
    }

    //! Add theory related options to the given options object.
    //!
    //! Should be called from the Clingo::App::register_options() method.
    //!
    //! @param opts the options object to register the theory options with
    void register_options(Options const &opts) const {
        if (theory_.register_options != nullptr) {
            Detail::handle_error(theory_.register_options(theory_.self, c_cast(opts)));
        }
    }

    //! Validate the previously parsed theory options.
    //!
    //! Should be called from the Clingo::App::validate_options() method.
    void validate_options() const {
        if (theory_.validate_options != nullptr) {
            Detail::handle_error(theory_.validate_options(theory_.self));
        }
    }

  private:
    clingo_theory_t theory_{};
};

inline void Control::main(Theory const &theory) const {
    Detail::handle_error(clingo_control_main(ctl_.get(), c_cast(theory)));
}

//! @}

} // namespace Clingo

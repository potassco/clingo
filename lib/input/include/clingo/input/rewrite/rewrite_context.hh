#pragma once

#include <clingo/input/options.hh>
#include <clingo/input/program.hh>
#include <clingo/input/statement.hh>
#include <clingo/input/term.hh>
#include <clingo/input/theory.hh>

#include <clingo/core/location.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <clingo/util/ordered_set.hh>
#include <clingo/util/unordered_map.hh>

namespace CppClingo::Input {

//! @addtogroup input_rewrite
//! @{

//! Enum for unary/binary operator arities.
enum class Arity : uint8_t {
    unary = 0,  //!< unary arity
    binary = 1, //!< binary arity
};

//! Enum for operator associativities.
enum class Associativity : uint8_t {
    left = 0,      //!< left associative
    right = 1,     //!< right associative
    non_assoc = 2, //!< no associativity
};

//! A parser for theory terms.
class TheoryTermParser {
  public:
    //! Add a theory operator definition to the term parser.
    void add(Logger &log, TheoryOpDefinition const &def);

    //! Check if the given operator is in the parse table reporting an error if absent.
    [[nodiscard]] auto check_operator(Logger &log, String op, Arity arity, Location const &loc) const -> bool;

    //! Parses the given unparsed term, replacing it by nested theory functions.
    //!
    //! Returns std::nullopt after reporting all unknown operators.
    auto parse(Logger &log, TheoryTermUnparsed const &term) const -> std::optional<TheoryTerm>;

    //! Check if there was an error in the operator definitions.
    [[nodiscard]] auto has_error() const -> bool { return has_error_; }

    //! Check if the given operator is defined with the given arity.
    [[nodiscard]] auto defined(std::string_view op, Arity arity) const -> bool;

  private:
    using Table = Util::unordered_map<std::pair<SharedString, Arity>, std::pair<int, Associativity>>;
    using Stack = std::vector<std::pair<SharedString, Arity>>;
    using Terms = std::vector<TheoryTerm>;

    //! Get priority and associativity of the given binary operator.
    auto priority_and_associativity_(String op) const -> std::pair<int, Associativity>;

    //! Get priority of the given unary or binary operator.
    auto priority_(String op, Arity arity) const -> int;

    //! Returns true if the stack has to be reduced.
    //!
    //! Returns true if the priority of the given binary operator is lower than the preceding operator on the stack.
    auto check_(String op) const -> bool;

    //! Combines the last unary or binary term on the stack.
    void reduce_() const;

    //! Find a position to split an undefined operator into defined ones.
    //!
    //! Operators are lexed greedily, so a missing space can join two
    //! operators like in `x*-y` or a separator and an operator like in
    //! `-x;-y`. Returns the length of the first part.
    [[nodiscard]] auto split_(std::string_view op, Arity arity) const -> std::optional<size_t>;

    Table table_;
    mutable Terms terms_;
    mutable Stack stack_;
    bool has_error_ = false;
};

//! A parser for theory atoms.
class TheoryAtomParser {
  public:
    //! Add a theory statement to the theory atom parser.
    void add_theory(Logger &log, StmTheory const &stm);

    //! Parse the given theory atom.
    //!
    //! Reports errors and returns std::nullopt if the atom is not defined,
    //! occurs in the wrong position, has an undefined guard, or contains
    //! unknown operators. Directives must be facts, which is indicated by the
    //! fact parameter (ignored for body atoms).
    template <bool has_sign>
    auto parse(Logger &log, TheoryAtom<has_sign> const &atom, bool fact) const -> std::optional<TheoryAtom<has_sign>>;

    //! Check if there was an error in the theory definitions.
    [[nodiscard]] auto has_error() const -> bool;

  private:
    using ParserIndex = size_t;
    using GuardTable = std::pair<SharedStringSet, ParserIndex>;
    using AtomTable = Util::unordered_map<std::pair<SharedString, size_t>,
                                          std::tuple<TheoryAtomType, ParserIndex, std::optional<GuardTable>>>;

    //! Report a guard operator that is not among the defined ones.
    void report_guard_(Logger &log, Location const &loc, String op, GuardTable const &guard) const;

    std::vector<TheoryTermParser> term_parsers_;
    AtomTable atom_table_;
    bool has_error_ = false;
};

//! A vector of term pairs where the second has been substituted by the first in some other term.
using AuxTermVec = std::vector<std::pair<Term, Term>>;

//! The parameters of a program part (their index is their position).
using ParamMap = Util::ordered_set<SharedString>;

//! Helper to pass arguments to rewrite functions.
class RewriteContext {
  public:
    //! Helper to pop auxiliary variable assignments.
    struct pop_ {
        //! Pop the last variable term map pushed.
        void operator()(RewriteContext *ctx) const { ctx->pop(); }
    };
    //! Helper to pop auxiliary variable assignments.
    using Guard = std::unique_ptr<RewriteContext, pop_>;
    //! Construct a rewrite context.
    RewriteContext(Logger &log, SymbolStore &store, RewriteOptions const &opts, TheoryAtomParser const &parser,
                   ParamMap const &param_map, ConstMap const &const_map)
        : log_{log}, opts_{opts}, parser_{parser}, const_map_{const_map}, param_map_{param_map}, gen_{store, {}, "_A"} {
    }
    //! Delete move/copy constructor.
    RewriteContext(RewriteContext &&) noexcept = delete;
    //! Initialize/reset the name generator.
    void init(StringSet names, char const *prefix) {
        aux_.clear();
        gen_.init(std::move(names), prefix);
    }
    //! Get the logger.
    [[nodiscard]] auto logger() const -> Logger & { return log_; }
    //! Get the rewrite options.
    [[nodiscard]] auto options() const -> RewriteOptions const & { return opts_; }
    //! Get the parser.
    [[nodiscard]] auto parser() const -> TheoryAtomParser const & { return parser_; }
    //! Get the symbol store.
    [[nodiscard]] auto store() const -> SymbolStore & { return gen_.store(); }
    //! Get the name generator.
    [[nodiscard]] auto gen() -> NameGen & { return gen_; }
    //! Check if the given identifier is a parameter defined by a program directive.
    //!
    //! If it is a parameter, return its index.
    [[nodiscard]] auto is_param(String name) const -> std::optional<size_t> {
        if (auto it = param_map_.find(name); it != param_map_.end()) {
            return std::distance(param_map_.begin(), it);
        }
        return std::nullopt;
    }
    //! Check if the given identifier is a parameter defined by a constant.
    //!
    //! If it is a parameter, return its value.
    [[nodiscard]] auto is_const(String name) const -> std::optional<Symbol> {
        if (auto it = const_map_.find(name); it != const_map_.end()) {
            assert(!is_param(name));
            return *it->second.second;
        }
        return std::nullopt;
    }
    //! Check if there is at least one parameter (from a program or const statement).
    [[nodiscard]] auto has_params() const -> bool { return !const_map_.empty() || !param_map_.empty(); }
    //! Get the variable term map.
    [[nodiscard]] auto aux() -> AuxTermVec & {
        assert(!aux_.empty());
        return aux_.back();
    }
    //! Pop the last variable term map pushed.
    void pop() {
        assert(!aux_.empty());
        aux_.pop_back();
    }
    //! Push a fresh variable term map.
    [[nodiscard]] auto push() -> Guard {
        aux_.emplace_back();
        return Guard{this};
    }

    //! Mark that there was an error during rewriting.
    //!
    //! The idea is that processing can continue despite this error to produce
    //! more than one error indicator to the user.
    void set_error() { has_error_ = true; }

    //! Clear the error flag and return its previous value.
    [[nodiscard]] auto clear_error() -> bool { return std::exchange(has_error_, false); }

    //! Check if there has been an error during rewriting.
    [[nodiscard]] auto has_error() const -> bool { return has_error_; }

    //! Check whether parts with variables are kept although their truth value is fixed.
    //!
    //! Simplification and bound computation remove parts whose truth value is
    //! fixed. In keep mode, parts with variables are kept instead to check
    //! their safety; the result must not be grounded.
    [[nodiscard]] auto keep_parts() const -> bool { return keep_parts_; }

    //! Enable or disable keep mode.
    void keep_parts(bool keep) { keep_parts_ = keep; }

    //! Mark that a part with variables has been removed because its truth value is fixed.
    void set_removed() { removed_ = true; }

    //! Clear the removal flag and return its previous value.
    [[nodiscard]] auto clear_removed() -> bool { return std::exchange(removed_, false); }

    //! Mark that an aggregate has been evaluated and replaced by a comparison.
    void set_aggregate_evaluated() { aggregate_evaluated_ = true; }

    //! Clear the evaluation flag and return its previous value.
    [[nodiscard]] auto clear_aggregate_evaluated() -> bool { return std::exchange(aggregate_evaluated_, false); }

  private:
    Logger &log_;                      //!< Logger to report messages.
    RewriteOptions const &opts_;       //!< The rewrite options.
    TheoryAtomParser const &parser_;   //!< The theory parser.
    ConstMap const &const_map_;        //!< Constant definitions.
    ParamMap const &param_map_;        //!< Map of Parameters.
    NameGen gen_;                      //!< Generator to create fresh variable names.
    std::vector<AuxTermVec> aux_;      //!< Vector of variable term pairs.
    bool has_error_ = false;           //!< Indicate that there was an error.
    bool keep_parts_ = false;          //!< Keep parts with variables whose truth value is fixed.
    bool removed_ = false;             //!< Indicate that parts with variables have been removed.
    bool aggregate_evaluated_ = false; //!< Indicate that an aggregate has been replaced by a comparison.
};

//! @}

} // namespace CppClingo::Input

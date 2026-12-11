#pragma once

#include <clingo/ground/base.hh>
#include <clingo/ground/literal.hh>
#include <clingo/ground/profile.hh>
#include <clingo/ground/term.hh>

#include <clingo/ground/instantiator.hh>

#include <clingo/core/core.hh>
#include <clingo/core/location.hh>
#include <clingo/core/output.hh>
#include <clingo/core/symbol.hh>

#include <memory_resource>

namespace CppClingo::Ground {

//! @addtogroup ground_stm
//! @{

//! Base class for groundable statements.
class Stm : public InstanceCallback {
  public:
    //! Get the body of the statement.
    [[nodiscard]] auto body() const -> ULitVec const & { return do_body(); }

    //! Get the important variables in the statement.
    //!
    //! This comprises all variables that have to be bound to provide relevant
    //! instances. Relevant important variables from the body are gathered
    //! separately. For example, normal rules should provide the variables in
    //! the rule head, and integrity constraint can return an empty set.
    [[nodiscard]] auto important() const -> VariableSet { return do_important(); }

    //! Print the statement.
    friend auto operator<<(std::ostream &out, Stm const &stm) -> std::ostream & {
        stm.do_print(out);
        return out;
    }

  private:
    virtual void do_print(std::ostream &out) const = 0;
    [[nodiscard]] virtual auto do_body() const -> ULitVec const & = 0;
    [[nodiscard]] virtual auto do_important() const -> VariableSet = 0;
};

//! A unique pointer holding a statement.
using UStm = std::unique_ptr<Stm>;
//! A vector of statements.
using UStmVec = std::vector<UStm>;

//! Helper class to prepare statements for grounding.
class Linearizer {
  public:
    //! Construct the linearizer.
    Linearizer(std::pmr::monotonic_buffer_resource &mbr, EstimateFunction fun, EstimateSelector sel,
               AssignmentHeuristic assign)
        : mbr_{&mbr}, fun_{fun}, sel_{sel}, assign_{assign} {}
    //! Indicate that a new domain is being prepared.
    void start(Queue &queue);
    //! Prepare a statement for grounding.
    //!
    //! The outer variables are bound before instantiation starts (see
    //! Instantiator::bind). This is used by nested instantiations, whose
    //! global variables are bound by the enclosing instantiation.
    void prepare(InstanceCallback &cb, ULitVec const &body, VariableSet important, VariableVec const &outer = {});

  private:
    //! Build the dependency graph among literals and variables and estimate unknown domain sizes.
    void build_(ULitVec const &lits, VariableVec const &outer);
    //! Create matchers for literals ordering them heuristically.
    auto order_(InstanceCallback &cb, std::vector<MatcherType> const &todo, VariableSet const &important,
                ULitVec const &lits, VariableVec const &outer) -> std::pair<Instantiator, std::optional<size_t>>;

    Queue *iqueue_ = nullptr;
    std::pmr::monotonic_buffer_resource *mbr_;
    std::vector<size_t> rec_;
    std::vector<std::vector<MatcherType>> todos_;
    std::vector<std::tuple<size_t, size_t, double>> queue_;
    //! A map from literal indices to provided variables.
    std::vector<std::tuple<size_t, std::vector<size_t>, std::vector<size_t>>> lit_map_;
    //! A map from variables to provided literals.
    std::vector<std::vector<size_t>> var_map_;
    //! The estimated size of domains that are not known yet.
    double estimate_ = 0;
    EstimateFunction fun_;
    EstimateSelector sel_;
    AssignmentHeuristic assign_;
};

//! A head atom of a normal, disjunctive, or choice rule.
struct RuleHead {
    //! Construct the head from a simple atom.
    explicit RuleHead(AtomSimple::value_type atom)
        : term{std::move(std::get<0>(atom))}, base{&std::get<1>(atom)}, indices{std::move(std::get<2>(atom))} {}

    //! The non-ground atom.
    UTerm term;
    //! The base of the atom.
    AtomBase *base;
    //! The indices of recursive body literals over the base.
    //!
    //! They are propagated when the rule adds atoms to the base.
    std::vector<size_t> indices;
    //! The atom of the current instance.
    Symbol atom = SymbolStore::sup();
};

//! A vector of rule heads.
using RuleHeadVec = std::vector<RuleHead>;

//! A statement capturing integrity constraints, normal, and disjunctive rules.
//!
//! The rule has no head, one head, or a disjunction of plain atoms.
class StmRule : public Stm {
  public:
    //! Construct the statement.
    StmRule(RuleHeadVec heads, ULitVec body, ProfileNodeInternal *node)
        : heads_{std::move(heads)}, body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();

    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    //! The heads of the rule; empty for integrity constraints.
    //!
    //! The body checks that no head is a fact and stores the atoms of the
    //! instance in the heads.
    RuleHeadVec heads_;
    ULitVec body_;
    std::vector<OutputStm::HeadAtom> out_;
    ProfileNodeInternal *node_;
};

//! A statement capturing choice rules over plain atoms.
//!
//! Heads that are facts or cannot be evaluated are dropped from an instance;
//! instances without heads are not output.
class StmChoiceRule : public Stm {
  public:
    //! Construct the statement.
    StmChoiceRule(RuleHeadVec heads, ULitVec body, ProfileNodeInternal *node)
        : heads_{std::move(heads)}, body_{std::move(body)}, node_{node} {
        assert(!heads_.empty());
    }

  private:
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    RuleHeadVec heads_;
    ULitVec body_;
    std::vector<OutputStm::HeadAtom> out_;
    ProfileNodeInternal *node_;
};

//! A statement capturing external directives.
class StmExternal : public Stm {
  public:
    //! Construct the statement.
    StmExternal(Location loc, Ground::UTerm atom, AtomBase &base, std::vector<size_t> indices, ULitVec body, UTerm type,
                ProfileNodeInternal *node)
        : loc_{loc}, type_{std::move(type)}, atom_{std::move(atom)}, base_{&base}, indices_{std::move(indices)},
          body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();

    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    void do_init(size_t gen) override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    void do_propagate(SymbolStore &store, OutputStm &out, Queue &queue) override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_is_important([[maybe_unused]] size_t index) const -> bool override { return false; }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    Location loc_;
    UTerm type_;
    //! The external atom.
    UTerm atom_;
    AtomBase *base_;
    //! A list of indices.
    //!
    //! Recursive body literals that unify with the external atom have matching indices.
    //! This allows for updating the indices of these literals while grounding.
    std::vector<size_t> indices_;
    ULitVec body_;
    Symbol res_atom_ = SymbolStore::sup();
    ProfileNodeInternal *node_;
    ExternalType res_type_ = ExternalType::free;
    bool logged_ = false;
};

//! A statement capturing weak constraints.
class StmWeakConstraint : public Stm {
  public:
    //! Construct the statement.
    StmWeakConstraint(UTerm weight, UTerm prio, UTermVec terms, ULitVec body, ProfileNodeInternal *node)
        : weight_{std::move(weight)}, prio_{std::move(prio)}, terms_{std::move(terms)}, body_{std::move(body)},
          node_{node} {
        init_();
    }

  private:
    void init_();
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    UTerm weight_;
    UTerm prio_;
    UTermVec terms_;
    ULitVec body_;
    Symbol res_weight_;
    Symbol res_prio_;
    SymbolVec res_terms_;
    ProfileNodeInternal *node_;
};

//! Statement capturing heuristic directives.
class StmHeuristic : public Stm {
  public:
    //! Construct the statement.
    StmHeuristic(UTerm atom, AtomBase &base, ULitVec body, UTerm weight, UTerm prio, UTerm type,
                 ProfileNodeInternal *node)
        : atom_{std::move(atom)}, base_{&base}, weight_{std::move(weight)}, prio_{std::move(prio)},
          type_{std::move(type)}, body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    UTerm atom_;
    AtomBase *base_;
    UTerm weight_;
    UTerm prio_;
    UTerm type_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    size_t offset_ = 0;
    Symbol res_weight_;
    Symbol res_prio_;
    HeuristicType res_type_ = HeuristicType::level;
};

//! A statement capturing edge directives.
class StmEdge : public Stm {
  public:
    //! Construct the statement.
    StmEdge(UTerm src, UTerm dst, ULitVec body, ProfileNodeInternal *node)
        : src_{std::move(src)}, dst_{std::move(dst)}, body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    UTerm src_;
    UTerm dst_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    Symbol res_src_;
    Symbol res_dst_;
};

//! A statement for show directives.
class StmShow : public Stm {
  public:
    //! Construct the statement.
    StmShow(UTerm term, ULitVec body, ProfileNodeInternal *node)
        : term_{std::move(term)}, body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    UTerm term_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    Symbol res_term_;
};

//! Statement capturing project directives.
class StmProject : public Stm {
  public:
    //! Construct the statement.
    StmProject(Location loc, UTerm atom, AtomBase &base, ULitVec body, ProfileNodeInternal *node)
        : loc_{loc}, atom_{std::move(atom)}, base_{&base}, body_{std::move(body)}, node_{node} {
        init_();
    }

  private:
    void init_();
    // Stm interface
    void do_print(std::ostream &out) const override;
    [[nodiscard]] auto do_body() const -> ULitVec const & override;
    [[nodiscard]] auto do_important() const -> VariableSet override;

    // InstanceCallback interface
    void do_print_head(std::ostream &out) const override;
    [[nodiscard]] auto do_report(EvalContext const &ctx) -> bool override;
    [[nodiscard]] auto do_priority() const -> size_t override { return std::numeric_limits<size_t>::max(); }
    [[nodiscard]] auto do_is_important([[maybe_unused]] size_t index) const -> bool override { return false; }
    [[nodiscard]] auto do_profile_node() const -> ProfileNodeInternal * override { return node_; }

    Location loc_;
    UTerm atom_;
    AtomBase *base_;
    ULitVec body_;
    ProfileNodeInternal *node_;
    size_t offset_ = 0;
    bool logged_ = false;
};

//! @}

} // namespace CppClingo::Ground

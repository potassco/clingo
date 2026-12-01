#include <clingo/input/statement.hh>
#include <clingo/input/theory.hh>

#include <catch2/catch_test_macros.hpp>

#include <concepts>
#include <utility>
#include <variant>

namespace CppClingo::Input::Test {

namespace {

// NOTE: Updating a record constructs it from its attributes in the order they
// are declared, so the constructor has to take them in that order. Updating
// without arguments copies the record and checks this at compile time.

//! Check that a record can be updated.
template <class T> constexpr auto updatable() -> bool {
    return std::same_as<decltype(std::declval<T const &>().update()), T>;
}

//! Check that all alternatives of a variant can be updated.
template <class... T> constexpr auto all_updatable([[maybe_unused]] std::variant<T...> const *var) -> bool {
    return (updatable<T>() && ...);
}

static_assert(all_updatable(static_cast<Term::Base const *>(nullptr)));
static_assert(all_updatable(static_cast<TheoryTerm::Base const *>(nullptr)));
static_assert(all_updatable(static_cast<Lit::Base const *>(nullptr)));
static_assert(all_updatable(static_cast<BdLit::Base const *>(nullptr)));
static_assert(all_updatable(static_cast<HdLit::Base const *>(nullptr)));
static_assert(all_updatable(static_cast<Stm::Base const *>(nullptr)));

// records that are not alternatives of the variants above
static_assert(updatable<Projection>() && updatable<ArgumentTuple>() && updatable<FormatFieldLiteral>() &&
              updatable<FormatFieldExpression>() && updatable<CondLit>() && updatable<SetAggregateElement>() &&
              updatable<BdLitAggregateElement>() && updatable<HdLitAggregateElement>() && updatable<TheoryElement>() &&
              updatable<TheoryRGuard>() && updatable<UnparsedElement>() && updatable<TheoryTermDefinition>() &&
              updatable<TheoryOpDefinition>() && updatable<TheoryAtomDefinition>() &&
              updatable<TheoryRGuardDefinition>() && updatable<OptimizeTuple>() && updatable<OptimizeElement>() &&
              updatable<Edge>());

} // namespace

} // namespace CppClingo::Input::Test

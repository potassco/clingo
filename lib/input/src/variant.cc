#include <clingo/input/program.hh> // IWYU pragma: keep (used in macros)

namespace CppClingo::Input {

// clang-format off
// NOLINTBEGIN(cppcoreguidelines-macro-usage,bugprone-macro-parentheses)
#define CLINGO_DEFINE_VARIANT(Name)                                                                                    \
    Name::Name(Name const &other) = default;                                                                           \
    Name::Name(Name &&other) noexcept = default;                                                                       \
    auto Name::operator=(Name const &other) -> Name & = default;                                                       \
    auto Name::operator=(Name &&other) noexcept -> Name & = default;                                                   \
    Name::~Name() = default;                                                                                           \
    auto Name::hash() const -> size_t { return Util::value_hash(base()); }                                             \
    auto operator==(Name const &a, Name const &b) -> bool { return a.base() == b.base(); }                             \
    auto operator<=>(Name const &a, Name const &b) -> std::strong_ordering { return a.base() <=> b.base(); }
// NOLINTEND(cppcoreguidelines-macro-usage,bugprone-macro-parentheses)
// clang-format on

CLINGO_DEFINE_VARIANT(Term)
CLINGO_DEFINE_VARIANT(TheoryTerm)
CLINGO_DEFINE_VARIANT(Lit)
CLINGO_DEFINE_VARIANT(HdLit)
CLINGO_DEFINE_VARIANT(BdLit)
CLINGO_DEFINE_VARIANT(Stm)

#undef CLINGO_DEFINE_VARIANT

} // namespace CppClingo::Input

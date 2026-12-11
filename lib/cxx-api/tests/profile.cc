#include <clingo/control.hh>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Clingo::Test {

namespace {

struct Fixture {
    Library lib;
    Control ctl = Control(lib, {"0", "--profile"});
};

} // namespace

TEST_CASE_METHOD(Fixture, "profile", "[cxx][profile]") {
    ctl.parse_string(R"(
        #const n = 10.
        { q(1..n,Y) } = 1 :- Y=1..n.
        { q(X,1..n) } = 1 :- X=1..n.
        :- q(X,Y), q(X',Y'), (X,Y)<(X',Y'), X'-X == |Y-Y'|.)");
    ctl.ground();

    auto profile = ctl.profile();
    REQUIRE(profile.size() == 3);
    // one of the generators
    auto &gen = profile.front();
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(gen));
    auto &gen_children = std::get<ProfileNodeInternal>(gen).children;
    auto &gen_rew = gen_children.front();
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(gen_rew));
    auto &gen_rew_children = std::get<ProfileNodeInternal>(gen_rew).children;

    //! the aggregate
    auto &gen_agg = gen_rew_children.front();
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(gen_agg));
    auto &gen_agg_prof = std::get<ProfileNodeInternal>(gen_agg).children.front();
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(gen_agg_prof));
    auto leaf = std::get<ProfileNodeLeaf>(gen_agg_prof);
    REQUIRE(leaf.type == ProfileType::step);
    REQUIRE(leaf.instances == 100);
    REQUIRE(leaf.matches >= 100);

    //! the generator
    auto &gen_stm_prof = gen_rew_children.back();
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(gen_stm_prof));
    leaf = std::get<ProfileNodeLeaf>(gen_stm_prof);
    REQUIRE(leaf.type == ProfileType::accu);
    REQUIRE(leaf.instances == 10);
    REQUIRE(leaf.matches >= 10);

    //! the integrity constraint
    auto &cns = profile.back();
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(cns));
    auto &cns_prof = std::get<ProfileNodeInternal>(cns).children.front();
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(cns_prof));
    leaf = std::get<ProfileNodeLeaf>(cns_prof);
    REQUIRE(leaf.type == ProfileType::step);
    REQUIRE(leaf.instances == 570);
    REQUIRE(leaf.matches >= 570);
}

TEST_CASE("profile facts of earlier steps", "[cxx][profile]") {
    // literals over facts, also facts of earlier steps, are decided before
    // grounding: the positive one is removed and the rule with the negative
    // one is dropped
    auto lib = Library{};
    auto ctl = Control{lib, {"--profile"}};
    ctl.parse_string("#program a. p(a). t(X) :- p(X).\n"
                     "#program b. c(1..2). b(X) :- c(X), t(a). d :- not t(a).");
    ctl.ground({{"a", {}}});
    ctl.ground({{"b", {}}});
    auto keys = std::vector<std::string>{};
    for (auto const &node : ctl.profile()) {
        if (auto const *stm = std::get_if<ProfileNodeInternal>(&node);
            stm != nullptr && (stm->key.starts_with("b(") || stm->key.starts_with("d "))) {
            keys.emplace_back(stm->key);
            if (auto const *rew = std::get_if<ProfileNodeInternal>(&stm->children.front()); rew != nullptr) {
                keys.emplace_back(rew->key);
            }
        }
    }
    REQUIRE(keys == std::vector<std::string>{"b(X) :- c(X); t(a).", "b(X) :- c(X)."});
}

TEST_CASE("profile atoms of earlier steps", "[cxx][profile]") {
    // atoms that are external or derived in earlier steps can be true, the
    // others cannot be derived when no head unifies with them; dropped
    // statements and statements that become facts are not profiled
    auto lib = Library{};
    auto ctl = Control{lib, {"--profile"}};
    ctl.parse_string("#program a. #external x(1). { z(1) }.\n"
                     "#program b. m :- x(1). n :- x(2). o(X) :- z(X). u(X) :- w(X). v :- not w(1).");
    ctl.ground({{"a", {}}});
    ctl.ground({{"b", {}}});
    auto keys = std::vector<std::string>{};
    for (auto const &node : ctl.profile()) {
        if (auto const *stm = std::get_if<ProfileNodeInternal>(&node);
            stm != nullptr && std::string_view{"mnouv"}.find(stm->key.front()) != std::string_view::npos) {
            keys.emplace_back(stm->key);
        }
    }
    REQUIRE(keys == std::vector<std::string>{"m :- x(1).", "o(X) :- z(X)."});
}

TEST_CASE("profile assignment order", "[cxx][profile]") {
    // binding the result of an assignment first turns it into a check
    auto matches = [](char const *mode) {
        auto lib = Library{};
        auto ctl = Control{lib, {"--profile", mode}};
        ctl.parse_string("p(1..3). q(1..4). s(X,Y) :- p(X), q(Y), X = Y*Y.\n"
                         "a(1..2). b(1..5). c(1..12). t(X,Y,Z) :- a(Y), b(X), c(Z), X = Y*Z.");
        ctl.ground();
        auto res = std::vector<size_t>{};
        for (auto const &node : ctl.profile()) {
            if (auto const *rule = std::get_if<ProfileNodeInternal>(&node);
                rule != nullptr && (rule->key.starts_with("s(") || rule->key.starts_with("t("))) {
                REQUIRE(std::holds_alternative<ProfileNodeLeaf>(rule->children.front()));
                res.emplace_back(std::get<ProfileNodeLeaf>(rule->children.front()).matches);
            }
        }
        return res;
    };
    // without the heuristic, p(X) and b(X) are bound first because their domains are smaller
    REQUIRE(matches("--assignment-heuristic=none") == std::vector<size_t>{17, 146});
    // binding q(Y) first lets the assignment compute X; binding b(X) after a(Y)
    // is penalized for Y and Z, so c(Z) is bound before it
    REQUIRE(matches("--assignment-heuristic=penalty") == std::vector<size_t>{10, 64});
    REQUIRE(matches("--assignment-heuristic=penalty,static") == std::vector<size_t>{10, 64});
    // once a(Y) is bound, b(X) is only penalized for Z, which is not enough to prefer c(Z)
    REQUIRE(matches("--assignment-heuristic=penalty,dynamic") == std::vector<size_t>{10, 146});
    // q(Y) is rewarded for X; neither a(Y) nor c(Z) alone lets the assignment compute X
    REQUIRE(matches("--assignment-heuristic=reward") == std::vector<size_t>{10, 146});
    // once a(Y) is bound, c(Z) is rewarded for X
    REQUIRE(matches("--assignment-heuristic=reward,dynamic") == std::vector<size_t>{10, 64});
    // the default
    REQUIRE(matches("0") == std::vector<size_t>{10, 64});
}

TEST_CASE_METHOD(Fixture, "profile sort literal", "[cxx][profile]") {
    ctl.parse_string("d(1..3). chain(X,Y) :- (X,Y) = #sort { Z : d(Z) }.");
    ctl.ground();

    auto profile = ctl.profile();
    REQUIRE(profile.size() == 2);
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(profile.back()));

    auto const &rule = std::get<ProfileNodeInternal>(profile.back());
    REQUIRE_FALSE(rule.children.empty());
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(rule.children.front()));

    auto const &sort = std::get<ProfileNodeInternal>(rule.children.front());
    REQUIRE(sort.key == "(X,Y) = #sort { Z: d(Z) }");
    REQUIRE(sort.nested);
    REQUIRE_FALSE(sort.children.empty());
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(sort.children.front()));

    auto const &leaf = std::get<ProfileNodeLeaf>(sort.children.front());
    REQUIRE(leaf.instances == 3);
    REQUIRE(leaf.matches >= 3);
}

TEST_CASE_METHOD(Fixture, "profile conditional literal", "[cxx][profile]") {
    // Z only occurs in a fact, so its values are not enumerated once an
    // element has been reported
    ctl.parse_string("d(1..3). e(1..2). { x(1..2) }. h :- x(Y) : e(Y), d(Z).");
    ctl.ground();

    auto profile = ctl.profile();
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(profile.back()));

    auto const &rule = std::get<ProfileNodeInternal>(profile.back());
    REQUIRE_FALSE(rule.children.empty());
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(rule.children.front()));

    auto const &cond = std::get<ProfileNodeInternal>(rule.children.front());
    REQUIRE(cond.key == "x(Y): e(Y), d(Z)");
    REQUIRE(cond.nested);
    REQUIRE_FALSE(cond.children.empty());
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(cond.children.front()));

    auto const &leaf = std::get<ProfileNodeLeaf>(cond.children.front());
    REQUIRE(leaf.instances == 2);
}

TEST_CASE_METHOD(Fixture, "profile multi-pass conditional literal order", "[cxx][profile]") {
    // the conditional literal binds H only by scanning its atoms, so the
    // lookup r(H,B) with B bound has to come first
    ctl.parse_string(R"(
        #const n=20.
        #defined c/1.
        r(H,n(H)) :- H=1..n.
        { t(n(B)) } :- B=1..n.
        t(n(1)) :- bot.
        bot :- r(H,B), t(B), bot : c(H).)");
    ctl.ground();

    auto profile = ctl.profile();
    auto it = std::ranges::find_if(profile, [](auto const &node) {
        return std::holds_alternative<ProfileNodeInternal>(node) &&
               std::get<ProfileNodeInternal>(node).key == "bot :- r(H,B); t(B); bot: c(H).";
    });
    REQUIRE(it != profile.end());
    auto const &rule = std::get<ProfileNodeInternal>(*it);
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(rule.children.back()));
    auto const &leaf = std::get<ProfileNodeLeaf>(rule.children.back());
    REQUIRE(leaf.instances == 20);
    REQUIRE(leaf.matches == 120);
}

TEST_CASE_METHOD(Fixture, "profile stratified body aggregate order", "[cxx][profile]") {
    // the aggregate binds no variables but needs a nested instantiation, so
    // the comparison has to filter X first
    ctl.parse_string(R"(
        d(1..20).
        e(X,Y) :- d(X), d(Y), Y < 3.
        p(X) :- d(X), #count { Y: e(X,Y) } > 1, X > 18.)");
    ctl.ground();

    auto profile = ctl.profile();
    auto it = std::ranges::find_if(profile, [](auto const &node) {
        return std::holds_alternative<ProfileNodeInternal>(node) &&
               std::get<ProfileNodeInternal>(node).key == "p(X) :- d(X); #count { Y: e(X,Y) } > 1; X>18.";
    });
    REQUIRE(it != profile.end());
    auto const &rule = std::get<ProfileNodeInternal>(*it);
    REQUIRE(std::holds_alternative<ProfileNodeInternal>(rule.children.front()));
    auto const &aggr = std::get<ProfileNodeInternal>(rule.children.front());
    REQUIRE(aggr.key == "#count { Y: e(X,Y) } > 1");
    REQUIRE(aggr.nested);
    REQUIRE(std::holds_alternative<ProfileNodeLeaf>(aggr.children.front()));
    // the elements are only grounded for X=19 and X=20
    REQUIRE(std::get<ProfileNodeLeaf>(aggr.children.front()).instances == 4);
}

TEST_CASE_METHOD(Fixture, "profile stratified assignment aggregate order", "[cxx][profile]") {
    // the aggregate binds S with few values, so q(S,Y) is matched with S
    // bound instead of enumerating q and checking the aggregate
    ctl.parse_string(R"(
        q(1..200,1..5).
        { c(1..3) }.
        h(S,Y) :- S = #count { X: c(X) }, q(S,Y).)");
    ctl.ground();

    auto profile = ctl.profile();
    auto it = std::ranges::find_if(profile, [](auto const &node) {
        return std::holds_alternative<ProfileNodeInternal>(node) &&
               std::get<ProfileNodeInternal>(node).key == "h(S,Y) :- S = #count { X: c(X) }; q(S,Y).";
    });
    REQUIRE(it != profile.end());
    auto const &children = std::get<ProfileNodeInternal>(*it).children;
    auto jt = std::ranges::find_if(children,
                                   [](auto const &child) { return std::holds_alternative<ProfileNodeLeaf>(child); });
    REQUIRE(jt != children.end());
    // S takes the values 0 to 3, and only 1 to 3 occur in q
    REQUIRE(std::get<ProfileNodeLeaf>(*jt).instances == 15);
    REQUIRE(std::get<ProfileNodeLeaf>(*jt).matches < 100);
}

TEST_CASE_METHOD(Fixture, "profile stratified sort aggregate order", "[cxx][profile]") {
    // the aggregate binds X with few values, so q(X,Y) is matched with X
    // bound instead of enumerating q and checking the aggregate
    ctl.parse_string(R"(
        q(1..200,1..5).
        { c(1..3) }.
        h(X,Y) :- (X,Z) = #sort { V: c(V) }, q(X,Y).)");
    ctl.ground();

    auto profile = ctl.profile();
    auto it = std::ranges::find_if(profile, [](auto const &node) {
        return std::holds_alternative<ProfileNodeInternal>(node) &&
               std::get<ProfileNodeInternal>(node).key == "h(X,Y) :- (X,Z) = #sort { V: c(V) }; q(X,Y).";
    });
    REQUIRE(it != profile.end());
    auto const &children = std::get<ProfileNodeInternal>(*it).children;
    auto jt = std::ranges::find_if(children,
                                   [](auto const &child) { return std::holds_alternative<ProfileNodeLeaf>(child); });
    REQUIRE(jt != children.end());
    // the pairs are (1,2), (1,3), and (2,3)
    REQUIRE(std::get<ProfileNodeLeaf>(*jt).instances == 15);
    REQUIRE(std::get<ProfileNodeLeaf>(*jt).matches < 100);
}

TEST_CASE_METHOD(Fixture, "profile stratified body aggregate early stop", "[cxx][profile]") {
    // the nested instantiation stops once the fact tuples decide the aggregate
    ctl.parse_string(R"(
        d(1..20).
        a :- #count { X: d(X) } > 2.
        b :- #count { X: d(X) } < 2.
        c :- #min { X: d(X) } < 5.
        e :- #sum { X: d(X) } > 2.)");
    ctl.ground();

    auto profile = ctl.profile();
    auto instances = [&](std::string_view key) -> std::optional<size_t> {
        for (auto const &node : profile) {
            if (!std::holds_alternative<ProfileNodeInternal>(node)) {
                continue;
            }
            for (auto const &child : std::get<ProfileNodeInternal>(node).children) {
                if (std::holds_alternative<ProfileNodeInternal>(child)) {
                    auto const &aggr = std::get<ProfileNodeInternal>(child);
                    if (aggr.key == key && std::holds_alternative<ProfileNodeLeaf>(aggr.children.front())) {
                        return std::get<ProfileNodeLeaf>(aggr.children.front()).instances;
                    }
                }
            }
        }
        return std::nullopt;
    };
    // a fact after three tuples
    REQUIRE(instances("#count { X: d(X) } > 2") == 3);
    // false after two tuples
    REQUIRE(instances("#count { X: d(X) } < 2") == 2);
    // a fact after the first tuple
    REQUIRE(instances("#min { X: d(X) } < 5") == 1);
    // weights might be negative, so all tuples are needed
    REQUIRE(instances("#sum { X: d(X) } > 2") == 20);
}

} // namespace Clingo::Test

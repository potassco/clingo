#include <clingo/app.hh>
#include <clingo/control.hh>

#include <catch2/catch_test_macros.hpp>

#include "cbs.hh"
#include "tempfile.hh"

#include <array>
#include <span>

namespace Clingo::Test {

class AppTest : public App {
  public:
    AppTest() { events.reserve(5); }
    auto parse_test(std::string_view value) -> bool {
        events.emplace_back("parse");
        REQUIRE(value == "x");
        return true;
    }

    auto do_program_name() noexcept -> std::string_view override { return "test"; }
    auto do_version() noexcept -> std::string_view override { return "1.2.3"; }
    void do_main(Control const &control, std::span<std::string_view const> files) override {
        events.emplace_back("main");
        if (auto val = control.config()["configuration"].value(); val == config.path().string()) {
            events.emplace_back("default");
        }
        control.parse_files(files);
        control.ground();
        std::ignore = control.solve({}, MCB{models});
    }
    void do_register_options(Options options) override {
        events.emplace_back("register");
        options.add("Clingo.Test", "test", "test description",
                    [this](std::string_view val) { return this->parse_test(val); });
        options.add_flag("Clingo.Test", "flag", "test description", flag);
        options.set_default_value("configuration", config.path().string());
    }

    void do_validate_options() override {
        events.emplace_back("validate");
        REQUIRE(flag);
    }

    Logger logger{[this](MessageCode code, std::string_view msg, [[maybe_unused]] Location const *loc,
                         [[maybe_unused]] std::span<Note const> notes) {
        if (code == MessageCode::operation_undefined) {
            events.emplace_back("logger");
            REQUIRE(msg.find("operation undefined") != std::string::npos);
        }
    }};
    MV models;
    TempFile config{""};
    std::vector<std::string> events;
    bool flag = false;
};

TEST_CASE("app", "[cxx][app]") {
    auto tmp = TempFile{"1 {a; b; c(1/0)}."};
    auto app = AppTest{};
    auto str = tmp.path().string();
    auto arg = std::array<std::string_view, 5>({str, "--outf=3", "--test=x", "--flag", "0"});

    auto lib = Library{LibraryFlags::none};
    auto ret = Clingo::main(lib, arg, &app, &app.logger);

    REQUIRE(ret == 30);
    REQUIRE(app.events == std::vector<std::string>{"register", "parse", "validate", "main", "default", "logger"});
    REQUIRE(app.models == MV{{"a"}, {"a", "b"}, {"b"}});
}

} // namespace Clingo::Test

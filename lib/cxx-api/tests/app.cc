#include <clingo/app.hh>
#include <clingo/control.hh>
#include <clingo/theory.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "cbs.hh"
#include "tempfile.hh"

#include <array>
#include <csignal>
#include <span>
#include <stdexcept>
#include <tuple>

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

    Logger logger{[this](Message const &msg) {
        if (msg.code == MessageCode::operation_undefined) {
            events.emplace_back("logger");
            REQUIRE(msg.text.find("operation undefined") != std::string::npos);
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

namespace {

//! The error raised if a signal stopped the search.
constexpr auto signal_error = "solving stopped by signal";

//! What the theory does after its search failed.
enum class OnFail : uint8_t { pass, other, stats, solve, model };

//! An application stopping the search with a signal on the first model.
class SignalApp : public App {
  public:
    explicit SignalApp(bool search, OnFail fail = OnFail::pass) : fail_{fail} {
        thy_.self = this;
        thy_.on_model = on_model_;
        thy_.on_stats = on_stats_;
        thy_.solve = search ? solve_ : nullptr;
    }

    void do_main(Control const &control, std::span<std::string_view const> files) override {
        control.parse_files(files);
        Detail::handle_error(clingo_control_main(c_cast(control), &thy_));
        finished_ = true;
        // the result has not been requested in the default flow
        REQUIRE_THROWS_WITH(control.solve(), signal_error);
    }

    //! The number of models found.
    [[nodiscard]] auto models() const -> size_t { return models_; }
    //! Whether the event handler of the custom search was notified about the
    //! interrupt.
    [[nodiscard]] auto interrupted() const -> bool { return interrupted_; }
    //! Whether the main function returned normally.
    [[nodiscard]] auto finished() const -> bool { return finished_; }

  private:
    static auto on_model_(void *self, [[maybe_unused]] clingo_model_t *model) -> bool {
        CLINGO_TRY {
            if (static_cast<SignalApp *>(self)->models_++ == 0) {
                std::ignore = std::raise(SIGINT);
                if (static_cast<SignalApp *>(self)->fail_ == OnFail::model) {
                    throw std::runtime_error("model failed");
                }
            }
        }
        CLINGO_CATCH;
    }
    static auto on_stats_(void *self, [[maybe_unused]] clingo_stats_t *stats) -> bool {
        CLINGO_TRY {
            if (static_cast<SignalApp *>(self)->fail_ == OnFail::stats) {
                throw std::runtime_error("statistics failed");
            }
        }
        CLINGO_CATCH;
    }
    static auto solve_(void *self, clingo_control_t *control, bool *handled) -> bool {
        CLINGO_TRY {
            *handled = true;
            auto &app = *static_cast<SignalApp *>(self);
            auto ctl = Control{control, true};
            try {
                std::ignore = ctl.solve({}, FinishHandler{app.interrupted_});
            } catch (std::exception const &e) {
                if (app.fail_ == OnFail::other) {
                    throw std::runtime_error(std::string{"search failed: "} + e.what());
                }
                if (app.fail_ == OnFail::solve || app.fail_ == OnFail::model) {
                    REQUIRE_THROWS_WITH(ctl.solve(), signal_error);
                }
                throw;
            }
        }
        CLINGO_CATCH;
    }

    //! Records whether the search was interrupted.
    struct FinishHandler : SolveEventHandler {
        explicit FinishHandler(bool &interrupted) : interrupted{&interrupted} {}
        void do_finish(SolveResult result) noexcept override { *interrupted = result.interrupted(); }
        bool *interrupted;
    };

    OnFail fail_;
    size_t models_ = 0;
    bool interrupted_ = false;
    bool finished_ = false;
    clingo_theory_t thy_ = {};
};

} // namespace

TEST_CASE("app signal", "[cxx][app][signal]") {
    // interrupted and satisfiable
    constexpr int code = 11;
    constexpr int error = 65;
    auto lib = Library{};
    auto run = [&lib](std::string_view prg, SignalApp &app) {
        auto tmp = TempFile{prg};
        auto str = tmp.path().string();
        return Clingo::main(lib, std::array<std::string_view, 3>{str, "--outf=3", "0"}, &app);
    };
    SECTION("main") {
        auto search = GENERATE(false, true);
        auto app = SignalApp{search};
        REQUIRE(run("{a(1..20)}.", app) == code);
        REQUIRE(app.finished());
        REQUIRE(app.models() == 1);
        REQUIRE(app.interrupted() == search);
    }
    SECTION("search solving again") {
        auto app = SignalApp{true, OnFail::solve};
        REQUIRE(run("{a(1..20)}.", app) == code);
        REQUIRE(app.finished());
        REQUIRE(app.models() == 1);
    }
    SECTION("incmode") {
        auto app = SignalApp{false};
        REQUIRE(run("#include <incmode>. {a(1..20)}.", app) == code);
        REQUIRE(app.finished());
        REQUIRE(app.models() == 1);
    }
    SECTION("other error of search") {
        auto app = SignalApp{true, OnFail::other};
        REQUIRE(run("{a(1..20)}.", app) == error);
        REQUIRE_FALSE(app.finished());
    }
    SECTION("error in model") {
        auto app = SignalApp{true, OnFail::model};
        REQUIRE(run("{a(1..20)}.", app) == error);
        REQUIRE_FALSE(app.finished());
        REQUIRE(app.models() == 1);
    }
    SECTION("error in statistics") {
        auto app = SignalApp{GENERATE(false, true), OnFail::stats};
        REQUIRE(run("{a(1..20)}.", app) == error);
        REQUIRE_FALSE(app.finished());
    }
}

} // namespace Clingo::Test

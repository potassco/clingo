#pragma once

#include <clingo/control.hh>
#include <clingo/core.hh>
#include <clingo/solve.hh>

#include <clingo/app.h>

#include <forward_list>

namespace Clingo {

//! @example app.cc
//! The example shows how to extend the clingo application.
//!
//! It behaves like a normal clingo but adds one option to override the default
//! program part to ground.
//!
//! This is the C++ version of @ref app.c and produces the same output.
//!
//! ## Code ##

//! @addtogroup cpp_app
//! @{

//! Object to add command-line options.
class Options {
  public:
    //! An option parser.
    //!
    //! The function takes the value to parse. It should throw
    //! std::invalid_argument if the value is invalid; other exceptions are
    //! propagated.
    using Parser = std::function<void(std::string_view value)>;
    //! A list of option parsers.
    using ParserList = std::forward_list<Parser>;

    //! Construct an options object.
    //!
    //! For internal use.
    //!
    //! @param opts the corresponding C type
    //! @param parsers a list to store option parsers in
    Options(clingo_options_t *opts, ParserList &parsers) : opts_{opts}, parsers_{&parsers} {}

    //! Convert the class to its underlying C type.
    //!
    //! @param x the options object to convert
    //! @return the C type
    friend auto c_cast(Options const &x) -> clingo_options_t * { return x.opts_; }

    //! Add an option that is processed with a custom parser.
    //!
    //! Note that the parser is responsible for storing the semantic value.
    //!
    //! Parameter option specifies the name(s) of the option. For example,
    //! "-p,ping" adds the short option "-p" and its long form "--ping". It is
    //! also possible to associate an option with a help level by prepending
    //! "@l" to the option specification. Options with a level greater than
    //! zero are only shown if the argument to help is greater or equal to l.
    //!
    //! @param group the section in the help output
    //! @param option the option specification
    //! @param description the option description
    //! @param parser a parser callback
    //! @param multi whether the option can be specified multiple times
    //! @param argument the value placeholder for the help output
    void add(std::string_view group, std::string_view option, std::string_view description, Parser parser,
             bool multi = false, std::optional<std::string_view> argument = std::nullopt) {
        parsers_->emplace_front(std::move(parser));
        static constexpr auto cparser = [](char const *value, size_t size, void *data) -> bool {
            auto &parser = *static_cast<Parser *>(data);
            CLINGO_TRY {
                parser({value, size});
            }
            CLINGO_CATCH;
        };
        Detail::handle_error(
            clingo_options_add(opts_, group.data(), group.size(), option.data(), option.size(), description.data(),
                               description.size(), cparser, static_cast<void *>(&parsers_->front()), multi,
                               argument ? argument->data() : nullptr, argument ? argument->size() : 0));
    }

    //! Add an option that is a simple flag.
    //!
    //! This function provides a simpler alternative to Options::add() to add
    //! flags, which do not take values. When the flag appears on the command
    //! line, the target parameter is set to true. Explicit values can also be
    //! provided using `--flag={yes|no}`.
    //!
    //! @param group the section in the help output
    //! @param option the option specification
    //! @param description the option description
    //! @param flag a reference to the semantic value
    void add_flag(std::string_view group, std::string_view option, std::string_view description, bool &flag) {
        Detail::handle_error(clingo_options_add_flag(opts_, group.data(), group.size(), option.data(), option.size(),
                                                     description.data(), description.size(), &flag));
    }

    //! Set `value` as default value for the option with the given name.
    //!
    //! @param option the name of the option
    //! @param value the default value
    void set_default_value(std::string_view option, std::string_view value) {
        Detail::handle_error(
            clingo_options_set_default_value(opts_, option.data(), option.size(), value.data(), value.size()));
    }

  private:
    clingo_options_t *opts_;
    ParserList *parsers_;
};

//! A callback to print the current model.
using ModelPrinter = std::function<void()>;

//! Interface to build applications on top of clingo.
class App {
  public:
    //! The default constructor.
    App() = default;
    //! Disable copying and moving.
    App(App &&other) = delete;
    //! Disable copying and moving.
    auto operator=(App &&other) -> App & = delete;
    //! The default destructor.
    virtual ~App() = default;

    //! Get the name of the application.
    //!
    //! Returns "clingo" by default.
    //!
    //! @return the name
    auto program_name() noexcept -> std::string_view { return do_program_name(); }

    //! Get the version of the application.
    //!
    //! Returns the clingo version by default.
    //!
    //! @return the version
    auto program_version() noexcept -> std::string_view { return do_version(); }

    //! Get the commit hash of the application.
    //!
    //! Returns an empty string by default.
    //!
    //! @return the commit hash
    auto commit_hash() noexcept -> std::string_view { return do_commit_hash(); }

    //! Run the main control flow.
    //!
    //! Does nothing by default.
    //!
    //! @param control the control object
    //! @param files the files to parse
    void main(Control const &control, std::span<std::string_view const> files) { do_main(control, files); }

    //! Customize model printing.
    //!
    //! Calls the default model printer by default.
    //!
    //! @param model the current model
    //! @param printer the default model printer
    void print_model(ConstModel model, ModelPrinter const &printer) { do_print_model(model, printer); }

    //! Optionally register additional application options.
    //!
    //! @param options the options object
    void register_options(Options options) { do_register_options(options); }

    //! Validate previously parsed options.
    //!
    //! Should throw std::invalid_argument if conflicting options are found.
    void validate_options() { do_validate_options(); }

    //! Get the logger of the application.
    //!
    //! The logger must outlive the run of the application. Returns nullptr
    //! by default to use the default logger.
    //!
    //! @return the logger or nullptr
    auto logger() noexcept -> Logger * { return do_logger(); }

  private:
    virtual void do_main(Control const &control, std::span<std::string_view const> files) {
        control.parse_files(files);
        control.main();
    }
    virtual void do_print_model([[maybe_unused]] ConstModel model, ModelPrinter const &printer) { printer(); }
    virtual void do_register_options([[maybe_unused]] Options options) {}
    virtual void do_validate_options() {}
    virtual auto do_program_name() noexcept -> std::string_view { return CLINGO_EXECUTABLE; }
    virtual auto do_version() noexcept -> std::string_view { return CLINGO_VERSION; }
    virtual auto do_commit_hash() noexcept -> std::string_view { return ""; }
    virtual auto do_logger() noexcept -> Logger * { return nullptr; }
};

namespace Detail {

struct AppData {
    App *app;
    Logger *logger;
    Options::ParserList parsers;
};

static constexpr clingo_application_t c_app = {
    [](void *data, clingo_string_t *name) -> void {
        auto &app_data = *static_cast<AppData *>(data);
        auto str = app_data.app->program_name();
        name->data = str.data();
        name->size = str.size();
    },
    [](void *data, clingo_string_t *version) -> void {
        auto &app_data = *static_cast<AppData *>(data);
        auto str = app_data.app->program_version();
        version->data = str.data();
        version->size = str.size();
    },
    [](void *data, clingo_string_t *version) -> void {
        auto &app_data = *static_cast<AppData *>(data);
        auto str = app_data.app->commit_hash();
        version->data = str.data();
        version->size = str.size();
    },
    [](clingo_control_t *ctl, clingo_string_t const *files, size_t size, void *data) -> bool {
        auto &app_data = *static_cast<AppData *>(data);
        CLINGO_TRY {
            auto cpp_ctl = Control{ctl, true};
            auto cpp_files =
                transform(std::span{files, size}, [](auto const &x) { return std::string_view{x.data, x.size}; });
            app_data.app->main(cpp_ctl, cpp_files);
        }
        CLINGO_CATCH;
    },
    [](clingo_model_t const *model, clingo_default_model_printer_t printer, void *printer_data, void *data) -> bool {
        auto &app_data = *static_cast<AppData *>(data);
        CLINGO_TRY {
            app_data.app->print_model(ConstModel{model},
                                      [printer, printer_data] { handle_error(printer(printer_data)); });
        }
        CLINGO_CATCH;
    },
    [](clingo_options_t *options, void *data) -> bool {
        auto &app_data = *static_cast<AppData *>(data);
        CLINGO_TRY {
            app_data.app->register_options(Options{options, app_data.parsers});
        }
        CLINGO_CATCH;
    },
    [](void *data) -> bool {
        auto &app_data = *static_cast<AppData *>(data);
        CLINGO_TRY {
            app_data.app->validate_options();
        }
        CLINGO_CATCH;
    },
    nullptr,
    nullptr,
};

//! The application callbacks of an application with a logger.
static constexpr clingo_application_t c_app_log = [] {
    auto app = c_app;
    app.log = [](clingo_message_t code, char const *message, size_t size, void *data) {
        logger_log(code, message, size, static_cast<AppData *>(data)->logger);
    };
    app.check = [](clingo_message_t code, void *data) {
        return logger_check(code, static_cast<AppData *>(data)->logger);
    };
    return app;
}();

} // namespace Detail

//! Run a clingo based application with the given arguments.
//!
//! @param lib the library to store symbols
//! @param arguments the command line arguments
//! @param app an optional application to customize solving
//! @return the exit code
inline auto main(Library &lib, std::span<std::string_view const> arguments = {}, App *app = nullptr) -> int {
    auto code = 1;
    try {
        auto c_args = Detail::transform(arguments, [](auto const &x) { return clingo_string_t{x.data(), x.size()}; });
        auto data = Detail::AppData{app, app != nullptr ? app->logger() : nullptr, {}};
        auto const *c_app = static_cast<clingo_application_t const *>(nullptr);
        if (app != nullptr) {
            c_app = data.logger == nullptr ? &Detail::c_app : &Detail::c_app_log;
        }
        auto res = clingo_main(c_cast(lib), c_args.data(), c_args.size(), c_app,
                               app != nullptr ? static_cast<void *>(&data) : nullptr, &code);
        Detail::handle_error_no_code(res, code);
    } catch (std::exception const &e) {
        auto name = app != nullptr ? app->program_name() : CLINGO_EXECUTABLE;
        fprintf(stderr, "*** ERROR: (%.*s): %s\n", static_cast<int>(name.size()), name.data(), e.what());
    }
    return code;
}

//! Run a clingo based application with the given arguments.
//!
//! Convenience overload to specify arguments via initializer_lists.
//!
//! @param lib the library to store symbols
//! @param arguments the command line arguments
//! @param app an optional application to customize solving
//! @return the exit code
inline auto main(Library &lib, std::initializer_list<std::string_view const> arguments, App *app = nullptr) -> int {
    return main(lib, std::span{arguments}, app);
}

//! @}

} // namespace Clingo

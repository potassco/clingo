#pragma once

#include <clingo/backend.hh>
#include <clingo/base.hh>
#include <clingo/config.hh>
#include <clingo/core.hh>
#include <clingo/ground.hh>
#include <clingo/observe.hh>
#include <clingo/profile.hh>
#include <clingo/propagate.hh>
#include <clingo/solve.hh>
#include <clingo/stats.hh>
#include <clingo/symbol.hh>

#include <clingo/control.h>

#include <cassert>
#include <exception>
#include <optional>
#include <span>

namespace Clingo {

class Theory;

namespace AST {

class Program;
auto c_cast(Program const &x) -> clingo_program_t *;

} // namespace AST

namespace Detail {

void join(clingo_control_t *ctl, clingo_program_t const *prg);

} // namespace Detail

//! @example control.cc
//! The example shows how to ground and solve a simple logic program, and print
//! its answer sets.
//!
//! This is the C++ version of @ref control.c and produces the same output.
//!
//! ## Code ##

//! @addtogroup cpp_control
//! @{

//! Class providing a view on the const directives in a logic program.
//!
//! The class models a map from parameter names to their values.
class ConstMap {
  public:
    //! The key type.
    using key_type = std::string_view;
    //! The mapped type.
    using mapped_type = Symbol;
    //! The value type.
    using value_type = std::pair<key_type, mapped_type>;
    //! The size type.
    using size_type = std::size_t;
    //! The difference type.
    using difference_type = std::ptrdiff_t;
    //! The reference type.
    using reference = value_type;
    //! The pointer type.
    using pointer = Detail::ArrowProxy<value_type>;
    //! The iterator type.
    using iterator = Detail::RandomAccessIterator<ConstMap>;

    //! Construct from the underlying C representation.
    //!
    //! For internal use.
    //!
    //! @param map the C representation of the constant map
    explicit ConstMap(clingo_const_map_t const *map) : map_{map} {}

    //! Check if the map contains the given key.
    //!
    //! @param name the key to check
    //! @return whether the key is contained in the map
    [[nodiscard]] auto contains(key_type name) const -> bool {
        return Detail::call<clingo_const_map_find>(map_, name.data(), name.size(), nullptr);
    }

    //! Get the value for the given key.
    //!
    //! @param name the key to look up
    //! @return the value for the key
    [[nodiscard]] auto operator[](key_type name) const -> mapped_type {
        clingo_symbol_t sym = 0;
        bool found = false;
        Detail::handle_error(clingo_const_map_find(map_, name.data(), name.size(), &sym, &found));
        return found ? Symbol{sym, true} : throw std::out_of_range{"key not found"};
    }

    //! Get the key value pair at the given index.
    //!
    //! @param index the index of the element
    //! @return the key value pair at the index
    [[nodiscard]] auto at(size_t index) const -> value_type {
        clingo_string_t name;
        clingo_symbol_t sym = 0;
        Detail::handle_error(clingo_const_map_at(map_, index, &name, &sym));
        return {{name.data, name.size}, Symbol{sym, true}};
    }

    //! Get the size of the map.
    //!
    //! @return the size of the map
    [[nodiscard]] auto size() const -> size_type { return Detail::call<clingo_const_map_size>(map_); }

    //! Get an iterator to the beginning of the map.
    //!
    //! @return an iterator to the beginning of the map
    [[nodiscard]] auto begin() const -> iterator { return iterator{*this, 0}; }

    //! Get an iterator to the end of the map.
    //!
    //! @return an iterator to the end of the map
    [[nodiscard]] auto end() const -> iterator { return iterator{*this, size()}; }

  private:
    clingo_const_map_t const *map_;
};

//! Enumeration of the control modes.
//!
//! This controls how the main function of the control object proceeds.
enum class ControlMode : clingo_mode_t // NOLINT
{
    //! Parse only.
    parse = clingo_mode_parse,
    //! Parse and rewrite.
    rewrite = clingo_mode_rewrite,
    //! Parse, rewrite, ground.
    ground = clingo_mode_ground,
    //! Parse, rewrite, ground, and solve.
    solve = clingo_mode_solve,
};

//! Enumeration of the flags for writing ASPIF files.
enum class WriteAspifFlags : clingo_write_aspif_mode_t // NOLINT
{
    //! No flags.
    none = 0,
    //! Write preamble.
    preamble = clingo_write_aspif_mode_preamble,
    //! Write preamble for newly created files.
    preamble_auto = clingo_write_aspif_mode_preamble_auto,
    //! Append to an existing file (or create it).
    append = clingo_write_aspif_mode_append,
    //! Whether to preprocess the program before writing.
    preprocess = clingo_write_aspif_mode_preprocess,
    //! Whether to write symbols in a structured format.
    symbols = clingo_write_aspif_mode_symbols,
};
//! Enable bitset operations for the WriteAspifFlags enumeration.
CLINGO_ENABLE_BITSET_ENUM(WriteAspifFlags);

//! Enumeration of the flags for solving a logic program.
enum class SolveFlags : clingo_solve_mode_bitset_t // NOLINT
{
    //! Standard event-based solving.
    empty = 0,
    //! Yield models as they are found.
    yield = clingo_solve_mode_yield,
    //! Asynchronously solve in the background.
    async = clingo_solve_mode_async,
    //! Call event handlers only while a call into clingo waits for the search.
    //!
    //! This is meant for language bindings that do not support multiple
    //! threads. Warnings of the solver are passed to the logger under the same
    //! rule; if that is not possible without waiting during a search, they are
    //! printed to stderr instead.
    lock = clingo_solve_mode_lock,
};
//! Enable bitset operations for the SolveFlags enumeration.
CLINGO_ENABLE_BITSET_ENUM(SolveFlags);

//! Enumeration of the types of statements that can be discarded.
enum class DiscardType : clingo_discard_type_t // NOLINT
{
    //! Discard minimize statements.
    minimize = clingo_discard_type_minimize,
    //! Discard project statements.
    project = clingo_discard_type_project,
};

//! The main control class for grounding and solving logic programs.
//!
//! Control objects are reference counted. For example, care must be taken not
//! to store objects by value in registered propagators to avoid reference
//! cycles.
//!
//! A control object has at most one open solve, ground, or backend handle.
//! While one is open, parsing, grounding, solving, and other changes of the
//! program throw a std::logic_error. With `--single-shot`, this holds for good
//! after the first solve call; afterward, the program can only be inspected.
class Control {
  public:
    //! Callback for injecting symbols into the grounding process.
    //!
    //! The callback takes the name of the function and the parameters as a
    //! string view and a span of symbols as arguments and returns a vector of
    //! symbols to inject.
    using Context = std::function<SymbolVector(std::string_view, SymbolSpan)>;

    //! Constructs a control object with the given library and arguments.
    //!
    //! @param lib the library to store symbols
    //! @param arguments the command-line arguments to pass to the control object
    //! @param logger the logger for messages (nullptr to create a default logger)
    explicit Control(Library const &lib, StringList arguments, Logger const *logger = nullptr)
        : Clingo::Control{lib, StringSpan{arguments}, logger} {}

    //! @copydoc Control(Library const &, StringList, Logger const *)
    explicit Control(Library const &lib, StringSpan arguments = {}, Logger const *logger = nullptr) {
        auto cstrs = Detail::transform(arguments, [](auto const &x) { return clingo_string_t{x.data(), x.size()}; });
        ctl_.reset(
            Detail::call<clingo_control_new>(c_cast(lib), cstrs.data(), arguments.size(), Detail::c_logger(logger)),
            false);
    }

    //! Constructs a control object from an existing C representation.
    //!
    //! For internal use.
    //!
    //! @param rep the C representation of the control object
    //! @param acquire whether to acquire the control object
    explicit Control(clingo_control_t *rep, bool acquire) : ctl_{rep, acquire} {}

    //! Cast to the C representation of the control object.
    //!
    //! @param ctl the control object to cast
    //! @return the C representation of the control object
    [[nodiscard]] friend auto c_cast(Control const &ctl) -> clingo_control_t * { return ctl.ctl_.get(); }

    //! Get the logger of the control object.
    //!
    //! The returned logger can be passed to other objects to share it.
    //!
    //! @return the logger
    [[nodiscard]] auto logger() const -> Logger { return Logger{clingo_control_logger(ctl_.get()), true}; }

    //! Get the control mode.
    //!
    //! @return the control mode
    [[nodiscard]] auto mode() const -> ControlMode {
        return static_cast<ControlMode>(Detail::call<clingo_control_mode>(ctl_.get()));
    }

    //! Write the current program to an ASPIF file.
    //!
    //! Note that the control object discards previously grounded programs
    //! after calls to solve(). Only the part of the program grounded after the
    //! last call to solve() or at the beginning is written to the file.
    //!
    //! If no path is given, clingo's internal output buffer is used instead of
    //! writing to a file. The buffer content can be accessed via
    //! Control::buffer(). If WriteAspifFlags::preamble_auto is used, the
    //! preamble is written unless the program is appended to existing
    //! content, i.e., unless WriteAspifFlags::append is used and the file
    //! exists or the buffer is not empty. In
    //! application mode, the buffer is printed to stdout and cleared after
    //! each major operation like grounding, so the preamble flag should be set
    //! explicitly in this case.
    //!
    //! The program has to be solved; if it is converted, a std::runtime_error
    //! is thrown.
    //!
    //! @param path the path to the ASPIF file
    //! @param flags the flags to use when writing the ASPIF file
    void write_aspif(std::optional<std::string_view> path, WriteAspifFlags flags = WriteAspifFlags::none) const {
        if (path && path->empty()) {
            throw std::invalid_argument{"path cannot be empty"};
        }
        auto path_view = path.value_or(std::string_view{});
        Detail::handle_error(clingo_control_write_aspif(ctl_.get(), path_view.data(), path_view.size(),
                                                        static_cast<clingo_write_aspif_mode_t>(flags)));
    }

    //! Parse files with the given paths.
    //!
    //! It is also possible to read files in aspif format. However, aspif files
    //! must be read before grounding to avoid redefinition errors. Multiple
    //! aspif files can be given, for example, in the order they have been
    //! output by write_aspif.
    //!
    //! @param files the paths to the files to parse
    void parse_files(StringSpan files) const {
        auto cfiles = Detail::transform(files, [](auto const &x) { return clingo_string_t{x.data(), x.size()}; });
        Detail::handle_error(clingo_control_parse_files(ctl_.get(), cfiles.data(), cfiles.size()));
    }

    //! Parse files with the given paths.
    //!
    //! It is also possible to read files in aspif format. However, aspif files
    //! must be read before grounding to avoid redefinition errors. Multiple
    //! aspif files can be given, for example, in the order they have been
    //! output by write_aspif.
    //!
    //! @param files the paths to the files to parse
    void parse_files(StringList files) const { parse_files(StringSpan{files.begin(), files.end()}); }

    //! Parse a logic program from a string.
    //!
    //! @param program the logic program to parse
    void parse_string(std::string_view program) const {
        Detail::handle_error(clingo_control_parse_string(ctl_.get(), program.data(), program.size()));
    }

    //! Ground the logic program with the given parameters.
    //!
    //! The given parts determine which program parts are grounded with which
    //! parameters. If no parts are given, the parts set via parts() (for
    //! example, by a parts directive) are grounded or, if there are none, the
    //! base part.
    //!
    //! Throws if an earlier grounding was interrupted or failed. The result
    //! may be ignored because this call cannot be interrupted and solving
    //! reports unsatisfiable programs, too.
    //!
    //! @param parts the parts to ground the control object with
    //! @param ctx the context to use for grounding
    //! @return the result of grounding
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    auto ground(std::optional<PartSpan> parts = std::nullopt, Context ctx = nullptr) const -> GroundResult {
        auto [default_parts, c_parts] = c_parts_(parts);
        constexpr static clingo_ground_event_handler_t handler = clingo_ground_event_handler_t{
            []([[maybe_unused]] char const *name, [[maybe_unused]] size_t name_size,
               [[maybe_unused]] size_t arguments_size, [[maybe_unused]] void *data, bool *result) -> bool {
                CLINGO_TRY {
                    *result = true;
                }
                CLINGO_CATCH;
            },
            []([[maybe_unused]] clingo_lib_t *lib, [[maybe_unused]] clingo_location_t const *location, char const *name,
               size_t name_size, clingo_symbol_t const *arguments, size_t arguments_size, void *data,
               clingo_symbol_callback_t symbol_callback, void *symbol_callback_data) -> bool {
                CLINGO_TRY {
                    auto &cb = *static_cast<std::function<SymbolVector(std::string_view, SymbolSpan)> *>(data);
                    auto syms = cb({name, name_size}, {cpp_cast(arguments), arguments_size});
                    auto const *c_syms = c_cast(syms.data());
                    return symbol_callback(c_syms, syms.size(), symbol_callback_data);
                }
                CLINGO_CATCH;
            },
            nullptr,
            nullptr,
        };

        auto res = clingo_ground_result_t{};
        Detail::handle_error(
            clingo_control_ground(ctl_.get(), c_parts.data(), c_parts.size(), ctx ? &handler : nullptr, &ctx, &res));
        return GroundResult{res};
    }

    //! Ground the control object with the given parts.
    //!
    //! Convenience overload to pass the parts as an initializer list.
    //!
    //! @param parts the parts to ground the control object with
    //! @param ctx the context to use for grounding
    //! @return the result of grounding
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    auto ground(std::initializer_list<Part> parts, Context ctx = nullptr) const -> GroundResult {
        return ground(PartSpan{parts}, std::move(ctx));
    }

    //! Ground the logic program with the given parameters.
    //!
    //! The given parts determine which program parts are grounded with which
    //! parameters. If no parts are given, the parts set via parts() are
    //! grounded or, if there are none, the base part.
    //!
    //! A handler implementing the GroundEventHandler interface can be given to
    //! handle grounding events. The handler is passed by value; use std::ref
    //! if you want to manage its lifetime externally. The handler is optional
    //! and can be set to nullptr to ignore events.
    //!
    //! Stopping grounding leaves the program partially grounded. Afterward,
    //! the control object can no longer be grounded or solved.
    //!
    //! @param parts the parts to ground the control object with
    //! @param handler the handler for grounding events
    //! @return a handle to the running ground call
    template <Detail::UserData<GroundEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto start_ground(std::optional<PartSpan> parts = std::nullopt, Handler &&handler = nullptr) const
        -> GroundHandle {
        auto [default_parts, c_parts] = c_parts_(parts);
        using UserData = Detail::UserDataTraits<Handler>;
        auto user_data = UserData::create(std::forward<Handler>(handler));
        clingo_ground_event_handler_t const *c_handler_ptr = nullptr;
        if constexpr (UserData::has_data) {
            if (UserData::has_value(user_data)) {
                static constexpr auto c_handler = clingo_ground_event_handler_t{
                    [](char const *name, size_t name_size, size_t arguments_size, void *data, bool *result) -> bool {
                        CLINGO_TRY {
                            *result = UserData::cast(data)->callable(std::string_view{name, name_size}, arguments_size);
                        }
                        CLINGO_CATCH;
                    },
                    []([[maybe_unused]] clingo_lib_t *lib, clingo_location_t const *location, char const *name,
                       size_t name_size, clingo_symbol_t const *arguments, size_t arguments_size, void *data,
                       clingo_symbol_callback_t symbol_callback, void *symbol_callback_data) -> bool {
                        CLINGO_TRY {
                            Location loc{location};
                            auto syms = UserData::cast(data)->call(loc, {name, name_size},
                                                                   {cpp_cast(arguments), arguments_size});
                            auto const *c_syms = c_cast(syms.data());
                            return symbol_callback(c_syms, syms.size(), symbol_callback_data);
                        }
                        CLINGO_CATCH;
                    },
                    [](clingo_ground_result_t result, void *data) {
                        UserData::cast(data)->finish(static_cast<GroundResult>(result));
                    },
                    [](void *data) { UserData::free(data); },
                };
                c_handler_ptr = &c_handler;
            }
        }
        clingo_ground_handle_t *handle = nullptr;
        Detail::handle_error(clingo_control_start_ground(ctl_.get(), c_parts.data(), c_parts.size(), c_handler_ptr,
                                                         UserData::release(user_data), &handle));
        return GroundHandle{handle};
    }

    //! @copydoc start_ground
    template <Detail::UserData<GroundEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto start_ground(std::initializer_list<Part> parts, Handler &&handler = nullptr) const
        -> GroundHandle {
        return start_ground(PartSpan{parts}, std::forward<Handler>(handler));
    }

    //! Get the base of the program.
    //!
    //! @return the base of the program
    [[nodiscard]] auto base() const -> Base { return Base{Detail::call<clingo_control_base>(ctl_.get())}; }

    //! Get the statistics of the control object.
    //!
    //! @return the statistics of the control object
    [[nodiscard]] auto stats() const -> StatsView {
        auto const *stats = Detail::call<clingo_control_stats>(ctl_.get());
        auto key = Detail::call<clingo_stats_root>(stats);
        return StatsView{stats, key};
    }

    //! Obtain the profiling data of the control object.
    //!
    //! To obtain profiling data, the control object must be created with the
    //! `--profile` option.
    //!
    //! @return a vector of profile nodes representing the profiling data
    auto profile() -> std::vector<ProfileNode> {
        struct Builder {
            static auto internal(size_t depth, char const *key, size_t key_size, bool nested, void *data) -> bool {
                CLINGO_TRY {
                    auto *self = static_cast<Builder *>(data);
                    assert(depth <= self->stack.size());
                    self->stack.resize(depth);
                    auto node = ProfileNodeInternal{std::string{key, key_size}, nested};
                    if (self->stack.empty()) {
                        self->roots.emplace_back(std::move(node));
                        self->stack.emplace_back(&self->roots.back());
                    } else {
                        auto &children = std::get<ProfileNodeInternal>(*self->stack.back()).children;
                        children.emplace_back(std::move(node));
                        self->stack.emplace_back(&children.back());
                    }
                }
                CLINGO_CATCH;
            }
            static auto leaf(size_t depth, clingo_profile_data_t *values, clingo_profile_type_t type, void *data)
                -> bool {
                CLINGO_TRY {
                    auto *self = static_cast<Builder *>(data);
                    assert(depth <= self->stack.size());
                    self->stack.resize(depth);
                    auto node = ProfileNodeLeaf{static_cast<ProfileType>(type), values->matches, values->instances,
                                                values->time_instantiate, values->time_propagate};
                    if (self->stack.empty()) {
                        self->roots.emplace_back(node);
                    } else {
                        std::get<ProfileNodeInternal>(*self->stack.back()).children.emplace_back(node);
                    }
                }
                CLINGO_CATCH;
            }

            std::vector<ProfileNode *> stack;
            std::vector<ProfileNode> roots;
        } builder;

        auto visitor = clingo_profile_visitor_t{&Builder::internal, &Builder::leaf};
        Detail::handle_error(clingo_control_profile(ctl_.get(), &visitor, &builder));
        return std::move(builder.roots);
    }

    //! Solve the grounded program with the given assumptions.
    //!
    //! The function throws an exception if a signal or time limit of an
    //! application stopped this or an earlier search.
    //!
    //! @param assumptions the assumptions to use for solving
    //! @param handler the solve event handler to report events to
    //! @return the solve result
    template <Detail::UserData<SolveEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto solve(ProgramLiteralSpan assumptions = {}, Handler &&handler = nullptr) const -> SolveResult {
        return solve_(std::forward<Handler>(handler), assumptions, SolveFlags::empty).get();
    }

    //! @copydoc solve
    template <Detail::UserData<SolveEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto solve(std::initializer_list<ProgramLiteral> assumptions, Handler &&handler = nullptr) const
        -> SolveResult {
        return solve_(std::forward<Handler>(handler), ProgramLiteralSpan{assumptions}, SolveFlags::empty).get();
    }

    //! Start solving the grounded program with the given assumptions and flags.
    //!
    //! Depending on the flags, models can be yielded as they are found and
    //! search can be started in the background. By default models are yielded
    //! as they are found.
    //!
    //! The function throws an exception if a signal or time limit of an
    //! application stopped an earlier search.
    //!
    //! @param assumptions the assumptions to use for solving
    //! @param flags the flags to use for solving
    //! @param handler the solve event handler to report events to
    //! @return a handle to the solve operation
    template <Detail::UserData<SolveEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto start_solve(ProgramLiteralSpan assumptions = {}, SolveFlags flags = SolveFlags::yield,
                                   Handler &&handler = nullptr) const -> SolveHandle {
        return solve_(std::forward<Handler>(handler), assumptions, flags);
    }

    //! @copydoc start_solve
    template <Detail::UserData<SolveEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto start_solve(std::initializer_list<ProgramLiteral> assumptions,
                                   SolveFlags flags = SolveFlags::yield, Handler &&handler = nullptr) const
        -> SolveHandle {
        return solve_(std::forward<Handler>(handler), ProgramLiteralSpan{assumptions}, flags);
    }

    //! Run the default ground and solve flow.
    //!
    //! The flow can be configured by specifying a control mode and the parts
    //! to ground.
    //!
    //! The function returns normally if a signal or time limit of an
    //! application stops the search, except if this happens in the main
    //! function of a script. The application should then finish because solving
    //! again throws an exception.
    void main() const { Detail::handle_error(clingo_control_main(ctl_.get(), nullptr)); }

    //! Run the default ground and solve flow using the given theory.
    //!
    //! The theory is used for all solve calls issued until the function
    //! returns, including the ones issued by the main function of a script or
    //! the incremental mode. It is prepared at the beginning of each solve
    //! call, and models and statistics are passed to it before they are passed
    //! to the event handler of the solve call. Hence, event handlers must not
    //! pass them to the theory again. If the theory implements a custom search,
    //! it replaces the solve call of the default flow. The theory is not used if
    //! the program is converted instead of solved.
    //!
    //! The theory has to be registered before calling this function and has to
    //! outlive the control object. Nested calls without a theory keep using the
    //! current one, and nested calls with a different theory fail.
    //!
    //! The header `clingo/theory.hh` has to be included to use this function.
    //!
    //! @param theory the theory to use
    void main(Theory const &theory) const;

    //! Interrupt the current solve operation.
    //!
    //! This function is thread-safe and can be called from any thread.
    void interrupt() const { clingo_control_interrupt(ctl_.get()); }

    //! Discard the statements of the given types.
    //!
    //! @param type the types of statements to discard
    void discard(DiscardType type) const {
        Detail::handle_error(clingo_control_discard(ctl_.get(), static_cast<clingo_discard_type_t>(type)));
    }

    //! Get the text buffer of the control object.
    //!
    //! Manually created control objects use this buffer to output statements
    //! to if the control mode has been set to parse, rewrite, or ground. It
    //! also receives the output of write_aspif() if no path is given.
    //!
    //! @return the contents of the text buffer
    [[nodiscard]] auto buffer() const -> std::string_view {
        auto [data, size] = Detail::call<clingo_control_buffer>(ctl_.get());
        return {data, size};
    }

    //! Replace the content of the text buffer of the control object.
    //!
    //! For example, assigning an empty string clears the buffer.
    //!
    //! @param value the new content of the text buffer
    void buffer(std::string_view value) const {
        Detail::handle_error(clingo_control_set_buffer(ctl_.get(), value.data(), value.size()));
    }

    //! Get the parts to ground.
    //!
    //! If no parts are set, the next call to ground would ground the base
    //! part.
    //!
    //! @return the parts to ground, or an empty optional if no parts are set
    [[nodiscard]] auto parts() const -> std::optional<PartVector> {
        clingo_part_t const *parts = nullptr;
        size_t size = 0;
        bool has_value = false;
        Detail::handle_error(clingo_control_get_parts(ctl_.get(), &parts, &size, &has_value));
        if (has_value) {
            return Detail::transform(std::span{parts, size}, [](auto const &part) {
                auto params = std::span{cpp_cast(part.params), part.params_size};
                return Part{{part.name, part.name_size}, {params.begin(), params.end()}};
            });
        }
        return std::nullopt;
    }

    //! Set the parts to ground.
    //!
    //! @param parts the parts to set
    void parts(PartList parts) const { this->parts(std::span{parts.begin(), parts.end()}); }

    //! Set the parts to ground.
    //!
    //! Use std::nullopt to ground the base part.
    //!
    //! @param parts the parts to set
    void parts(std::optional<PartSpan> parts) const {
        if (parts) {
            auto cparts = Detail::transform(*parts, [](auto const &part) {
                return clingo_part_t{
                    part.name.data(),
                    part.name.size(),
                    c_cast(part.params.data()),
                    part.params.size(),
                };
            });
            Detail::handle_error(clingo_control_set_parts(ctl_.get(), cparts.data(), cparts.size(), true));
        } else {
            Detail::handle_error(clingo_control_set_parts(ctl_.get(), nullptr, 0, true));
        }
    }

    //! Get the configuration of the control object.
    //!
    //! @return the configuration of the control object
    [[nodiscard]] auto config() const -> Config {
        auto *config = Detail::call<clingo_control_config>(ctl_.get());
        auto key = Detail::call<clingo_config_root>(config);
        return Config{config, key};
    }

    //! Get the constant map of the control object.
    //!
    //! @return the constant map of the control object
    [[nodiscard]] auto const_map() const -> ConstMap {
        return ConstMap{Detail::call<clingo_control_const_map>(ctl_.get())};
    }

    //! Inspect the current ground program held by the control object.
    //!
    //! The program has to be solved; if it is converted, a std::runtime_error
    //! is thrown.
    //!
    //! @param obs the observer to use for inspecting the program
    //! @param preprocess whether to preprocess the program before observing
    void observe(Observer &obs, bool preprocess = true) const { obs.observe(ctl_.get(), preprocess); }

    //! Get the backend of the control object.
    //!
    //! @return the backend of the control object
    [[nodiscard]] auto backend() const -> ProgramBackend {
        return ProgramBackend{Detail::call<clingo_control_backend>(ctl_.get())};
    }

    //! Register a propagator with the control object.
    //!
    //! The propagator must implement the Propagator or the Heuristic
    //! interface, it can be passed by value, std::ref, or std::unique_ptr.
    //!
    //! @param propagator the propagator to register
    //! @return a reference to the registered propagator
    template <Detail::UserData<Propagator, false> P> auto register_propagator(P &&propagator) const -> decltype(auto) {
        using UserData = Detail::UserDataTraits<P>;
        auto user_data = UserData::create(std::forward<P>(propagator));
        if (!UserData::has_value(user_data)) {
            throw std::invalid_argument{"propagator cannot be null"};
        }
        auto &res = *UserData::get(user_data);

        static constexpr auto decide = [] {
            if constexpr (std::is_base_of_v<Heuristic, typename UserData::ValueType>) {
                return [](clingo_assignment_t const *assignment, clingo_literal_t fallback, void *data,
                          clingo_literal_t *decision) -> bool {
                    CLINGO_TRY {
                        *decision = UserData::cast(data)->decide(Assignment{assignment}, fallback);
                    }
                    CLINGO_CATCH;
                };
            } else {
                return nullptr;
            }
        };

        static constexpr auto c_propagator = clingo_propagator_t{
            [](clingo_assignment_t const *assignment, clingo_propagate_init_t *init, void *data) -> bool {
                CLINGO_TRY {
                    UserData::cast(data)->init(Assignment{assignment}, PropagateInit{init});
                }
                CLINGO_CATCH;
            },
            [](clingo_assignment_t const *assignment, clingo_propagate_control_t *control, void *data) {
                CLINGO_TRY {
                    UserData::cast(data)->attach(Assignment{assignment}, PropagateControl{control});
                }
                CLINGO_CATCH;
            },
            [](clingo_assignment_t const *assignment, clingo_propagate_control_t *control,
               clingo_literal_t const *changes, size_t size, void *data) -> bool {
                CLINGO_TRY {
                    UserData::cast(data)->propagate(Assignment{assignment}, PropagateControl{control},
                                                    SolverLiteralSpan{changes, size});
                }
                CLINGO_CATCH;
            },
            [](clingo_assignment_t const *assignment, clingo_literal_t const *changes, size_t size, void *data) {
                try {
                    UserData::cast(data)->undo(Assignment{assignment}, SolverLiteralSpan{changes, size});
                } catch (std::exception const &e) {
                    fprintf(stderr, "panic: %s\n", e.what());
                    std::terminate();
                }
            },
            [](clingo_assignment_t const *assignment, clingo_propagate_control_t *control, void *data) -> bool {
                CLINGO_TRY {
                    UserData::cast(data)->check(Assignment{assignment}, PropagateControl{control});
                }
                CLINGO_CATCH;
            },
            decide(),
            [](void *data) { UserData::free(data); },
        };

        Detail::handle_error(
            clingo_control_register_propagator(ctl_.get(), &c_propagator, UserData::release(user_data)));
        return res;
    }

    //! Join the given non-ground program to the current control object.
    //!
    //! @param prg the program to join
    void join(AST::Program const &prg) const { Detail::join(ctl_.get(), c_cast(prg)); }

  private:
    friend class Detail::intrusive_handle<Control, clingo_control_t>;

    static auto acquire(clingo_control_t *ptr) { clingo_control_acquire(ptr); }

    static auto release(clingo_control_t *ptr) { clingo_control_release(ptr); }

    template <Detail::UserData<SolveEventHandler> Handler = std::nullptr_t>
    [[nodiscard]] auto solve_(Handler &&handler, ProgramLiteralSpan const &assumptions, SolveFlags flags) const
        -> SolveHandle {
        using UserData = Detail::UserDataTraits<Handler>;
        auto user_data = UserData::create(std::forward<Handler>(handler));
        clingo_solve_event_handler_t const *c_handler_ptr = nullptr;
        if constexpr (UserData::has_data) {
            if (UserData::has_value(user_data)) {
                static constexpr auto c_solve_event_handler = clingo_solve_event_handler_t{
                    [](clingo_model_t *model, void *data, bool *goon) -> bool {
                        CLINGO_TRY {
                            auto *hnd = UserData::cast(data);
                            assert(hnd != nullptr);
                            auto mdl = Model{model};
                            *goon = hnd->model(mdl);
                            return true;
                        }
                        CLINGO_CATCH;
                    },
                    [](int64_t const *values, size_t size, void *data) -> bool {
                        CLINGO_TRY {
                            auto *hnd = UserData::cast(data);
                            assert(hnd != nullptr);
                            hnd->unsat({values, size});
                        }
                        CLINGO_CATCH;
                    },
                    [](clingo_stats_t *stats, void *data) -> bool {
                        CLINGO_TRY {
                            auto *hnd = UserData::cast(data);
                            assert(hnd != nullptr);
                            uint64_t root = Detail::call<clingo_stats_root>(stats);
                            uint64_t step = Detail::call<clingo_stats_map_add_subkey>(
                                stats, root, clingo_user_stats_step.data, clingo_user_stats_step.size,
                                clingo_stats_type_map);
                            uint64_t accu = Detail::call<clingo_stats_map_add_subkey>(
                                stats, root, clingo_user_stats_accu.data, clingo_user_stats_accu.size,
                                clingo_stats_type_map);
                            hnd->stats(Stats{stats, step}, Stats{stats, accu});
                        }
                        CLINGO_CATCH;
                    },
                    [](clingo_solve_result_bitset_t result, void *data) -> void {
                        auto *hnd = UserData::cast(data);
                        assert(hnd != nullptr);
                        hnd->finish(static_cast<SolveResult>(result));
                    },
                    [](void *data) { UserData::free(data); },
                };
                c_handler_ptr = &c_solve_event_handler;
            }
        }

        clingo_solve_handle_t *res = nullptr;
        Detail::handle_error(clingo_control_solve(ctl_.get(), static_cast<clingo_solve_mode_bitset_t>(flags),
                                                  assumptions.data(), assumptions.size(), c_handler_ptr,
                                                  UserData::release(user_data), &res));
        return SolveHandle{res};
    }

    //! Convert parts to their C representation.
    //!
    //! Returns a pair:
    //! - The first element stores the default value for parts if none are
    //!   provided.
    //! - The second element is a vector of C representations, which may
    //!   reference the first element.
    [[nodiscard]] auto c_parts_(std::optional<PartSpan> parts = std::nullopt) const
        -> std::pair<std::optional<PartVector>, std::vector<clingo_part_t>> {
        auto res = std::pair<std::optional<PartVector>, std::vector<clingo_part_t>>{};
        auto &[default_parts, c_parts] = res;
        if (!parts) {
            parts = default_parts = this->parts();
        }
        if (!parts) {
            static auto default_part = Part{"base", {}};
            parts = PartSpan{&default_part, 1};
        }
        assert(parts);
        c_parts.reserve(parts->size());
        for (auto const &part : *parts) {
            c_parts.emplace_back(part.name.data(), part.name.size(), c_cast(part.params.data()), part.params.size());
        }
        return res;
    }

    Detail::intrusive_handle<Control, clingo_control_t> ctl_;
};

//! @}

} // namespace Clingo

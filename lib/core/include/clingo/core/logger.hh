#pragma once

#include <clingo/core/location.hh>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#else
#define isatty(X) false
#endif

namespace CppClingo {

//! @addtogroup core_logger
//! @{

//! The default message limit.
static constexpr size_t default_message_limit = 25;

//! Codes of messages.
//!
//! Codes larger or equal to error indicate non-recoverable runtime errors.
enum class MessageCode : uint8_t {
    trace = 0,                    //! Trace messages.
    debug = 1,                    //! Debug messages.
    info = 2,                     //! Generic info messages.
    info_operation_undefined = 3, //! Info message for undefined operations.
    info_atom_undefined = 4,      //! Info message for undefined atoms.
    info_file_included = 5,       //! Info message for duplicate includes.
    info_global_variable = 6,     //! Info message for global variables.
    warn = 7,                     //! A warning.
    error = 8,                    //! An error.
};

//! Log levels for coarse-grained configuration of logging.
enum class LogLevel : uint8_t {
    trace = static_cast<uint8_t>(MessageCode::trace), //!< Trace as much as possible.
    debug = static_cast<uint8_t>(MessageCode::debug), //!< Output debug messages.
    info = static_cast<uint8_t>(MessageCode::info),   //!< Output info messages.
    warn = static_cast<uint8_t>(MessageCode::warn),   //!< Output warnings.
    error = static_cast<uint8_t>(MessageCode::error), //!< Output errors.
};

//! Exception to indicate that parsing failed.
class parse_error : public std::runtime_error {
  public:
    //! Default constructor.
    parse_error() : std::runtime_error{"parsing failed"} {}
};

//! Exception to indicate that parsing failed.
class rewrite_error : public std::runtime_error {
  public:
    //! Default constructor.
    rewrite_error() : std::runtime_error{"rewriting failed"} {}
};

//! Exception to indicate that grounding failed.
class ground_error : public std::runtime_error {
  public:
    //! Default constructor.
    ground_error() : std::runtime_error{"grounding failed"} {}
};

//! A note attached to a message.
//!
//! Notes point to related source code, for example, to a previous definition.
//!
//! The layout of notes matches the one of notes in the C API, so that arrays
//! of notes can be passed between the APIs without copying.
class Note {
  public:
    //! Construct a note with the given text and optional location.
    explicit Note(std::string_view text, Location const *loc = nullptr)
        : text_{text.data()}, size_{text.size()}, loc_{loc} {}
    //! The text of the note.
    [[nodiscard]] auto text() const -> std::string_view { return {text_, size_}; }
    //! The location of the note (may be nullptr).
    [[nodiscard]] auto loc() const -> Location const * { return loc_; }

  private:
    char const *text_;
    size_t size_;
    Location const *loc_;
};

//! A message reported via a logger.
struct Message {
    MessageCode code;            //!< The message code.
    std::string_view text;       //!< The text of the message.
    Location const *loc;         //!< The location of the message (may be nullptr).
    std::span<Note const> notes; //!< The notes of the message.
};

//! Logger to report messages to stderr or via an output function.
//!
//! The logger decides which messages are reported: messages below the log
//! level and with disabled codes are dropped, and at most the given limit of
//! info messages and warnings is reported; trace and debug messages do not
//! count. Errors are always reported and do not count either.
//!
//! Reported messages are passed to the output function or, without one,
//! printed to stderr. Messages consist of a code, a text, an optional
//! location, and a sequence of notes. On stderr, they are printed in the form
//! `<location>: <type>: <text>` followed by one line `<location>: note:
//! <text>` per note; the texts do not include the locations and types.
//!
//! All state is atomic, so messages can be reported and the logger can be
//! configured concurrently. The output function may be called concurrently
//! and has to take care of this itself.
class Logger {
  public:
    //! Function to output reported messages.
    //!
    //! The message is only valid during the call.
    using Output = std::function<void(Message const &)>;
    //! Construct a logger.
    //!
    //! @param output the output function (empty to print to stderr)
    //! @param limit the message limit (0 for no limit)
    explicit Logger(Output output = nullptr, size_t limit = default_message_limit)
        : output_{std::move(output)}, color_{output_ == nullptr && isatty(fileno(stderr)) == 1} {
        set_limit(limit);
    }
    Logger(Logger const &other) = delete;
    Logger(Logger &&other) = delete;
    auto operator=(Logger const &other) -> Logger & = delete;
    auto operator=(Logger &&other) -> Logger & = delete;
    ~Logger() = default;

    //! Check if a message with the given code should be reported.
    //!
    //! This counts against the message limit, so if this function returns
    //! true, the message has to be printed.
    [[nodiscard]] auto check(MessageCode code) -> bool;
    //! Report a message if check() accepts it.
    void log(MessageCode code, std::string_view text, Location const *loc = nullptr, std::span<Note const> notes = {}) {
        if (check(code)) {
            print(code, text, loc, notes);
        }
    }
    //! Enable or disable a message code.
    //!
    //! Note that errors cannot be disabled and are always reported.
    void enable(MessageCode code, bool enable);
    //! Check if messages with the given code might be reported.
    //!
    //! Unlike check(), this function only takes the log level and disabled
    //! message codes into account.
    [[nodiscard]] auto enabled(MessageCode code) const -> bool;
    //! Set the message limit (0 for no limit) and reset the count.
    void set_limit(size_t limit) {
        limit_.store(limit, std::memory_order_relaxed);
        remaining_.store(limit == 0 ? std::numeric_limits<size_t>::max() : limit, std::memory_order_relaxed);
    }
    //! Get the message limit (0 for no limit).
    [[nodiscard]] auto limit() const -> size_t { return limit_.load(std::memory_order_relaxed); }
    //! Whether messages are passed to an output function instead of stderr.
    [[nodiscard]] auto has_output() const -> bool { return output_ != nullptr; }
    //! Unconditionally output a message with a given code.
    void print(MessageCode code, std::string_view text, Location const *loc = nullptr,
               std::span<Note const> notes = {}) {
        print(Message{code, text, loc, notes});
    }
    //! Unconditionally output a message.
    void print(Message const &msg);
    //! Format a message as it is printed to stderr.
    //!
    //! @param msg the message
    //! @param color whether to color the message and note types
    [[nodiscard]] static auto format(Message const &msg, bool color = false) -> std::string;
    //! Whether messages printed to stderr are colored.
    [[nodiscard]] auto color() const -> bool { return color_.load(std::memory_order_relaxed); }
    //! Set the log level.
    //!
    //! Messages with codes below the level are dropped; errors are always
    //! reported.
    void set_level(LogLevel level) { level_.store(level, std::memory_order_relaxed); }
    //! Get the log level.
    [[nodiscard]] auto level() const -> LogLevel { return level_.load(std::memory_order_relaxed); }
    //! Explicitly enable or disable coloring.
    //!
    //! Messages passed to an output function are never colored.
    void enable_color(bool color) { color_.store(color && output_ == nullptr, std::memory_order_relaxed); }

  private:
    [[nodiscard]] static auto message_prefix_(MessageCode code, bool color) -> std::string_view;

    Output output_;
    std::atomic<size_t> limit_ = 0;
    std::atomic<size_t> remaining_ = 0;
    std::atomic<LogLevel> level_ = LogLevel::info;
    std::atomic<uint16_t> disabled_ = 0;
    std::atomic<bool> color_ = false;
};

//! Helper class to ease logging.
//!
//! The message is output when the reporter is destroyed.
class Report {
  public:
    //! Construct reporter.
    Report(Logger &p, MessageCode code) : log_(p), code_(code) {}
    //! Construct reporter with additional location information.
    Report(Logger &p, MessageCode code, Location const &loc) : log_(p), code_(code), loc_{loc} {}
    Report(Report const &other) = delete;
    Report(Report &&other) = delete;
    auto operator=(Report const &other) -> Report & = delete;
    auto operator=(Report &&other) -> Report & = delete;
    //! Destroy the reporter and output message.
    ~Report() noexcept(false) // NOLINT
    {
        flush_note_();
        log_.print(code_, out_.view(), loc_ ? &*loc_ : nullptr, notes_);
    }
    //! Get message sink.
    [[nodiscard]] auto out() -> std::ostringstream & { return out_; }
    //! Start a new note and get its sink.
    [[nodiscard]] auto note() -> std::ostringstream & { return note_(nullptr); }
    //! Start a new note with the given location and get its sink.
    [[nodiscard]] auto note(Location const &loc) -> std::ostringstream & {
        return note_(&note_locs_.emplace_back(loc));
    }

  private:
    auto note_(Location const *loc) -> std::ostringstream & {
        flush_note_();
        note_texts_.emplace_back();
        notes_.emplace_back(std::string_view{}, loc);
        return note_out_;
    }
    //! Store the text of the current note.
    //!
    //! This does not allocate memory, so that destroying the reporter can only
    //! fail when printing the message.
    void flush_note_() {
        if (!notes_.empty()) {
            auto &text = note_texts_.back();
            text = std::move(note_out_).str();
            note_out_.str({});
            notes_.back() = Note{text, notes_.back().loc()};
        }
    }

    std::ostringstream out_;
    std::ostringstream note_out_;
    // NOTE: deques keep the addresses of their elements stable
    std::deque<Location> note_locs_;
    std::deque<std::string> note_texts_;
    std::vector<Note> notes_;
    Logger &log_;
    MessageCode code_;
    std::optional<Location> loc_;
};

inline auto Logger::check(MessageCode code) -> bool {
    // report errors unconditionally
    if (code >= MessageCode::error) {
        return true;
    }
    if (!enabled(code)) {
        return false;
    }
    // report trace and debug messages without reducing the limit
    if (code < MessageCode::info) {
        return true;
    }
    auto cur = remaining_.load(std::memory_order_relaxed);
    while (cur > 0) {
        if (cur == std::numeric_limits<size_t>::max() ||
            remaining_.compare_exchange_weak(cur, cur - 1, std::memory_order_relaxed)) {
            return true;
        }
    }
    // ignore the message due to limit
    return false;
}

inline void Logger::enable(MessageCode code, bool enable) {
    auto bit = static_cast<uint16_t>(1U << static_cast<unsigned>(code));
    if (enable) {
        disabled_.fetch_and(static_cast<uint16_t>(~bit), std::memory_order_relaxed);
    } else {
        disabled_.fetch_or(bit, std::memory_order_relaxed);
    }
}

inline auto Logger::enabled(MessageCode code) const -> bool {
    if (code >= MessageCode::error) {
        return true;
    }
    auto bit = static_cast<uint16_t>(1U << static_cast<unsigned>(code));
    return code >= static_cast<MessageCode>(level_.load(std::memory_order_relaxed)) &&
           (disabled_.load(std::memory_order_relaxed) & bit) == 0;
}

inline void Logger::print(Message const &msg) {
    if (output_ != nullptr) {
        try {
            output_(msg);
        } catch (std::exception const &e) {
            fprintf(stderr, "logging failed: %s\n", e.what());
            fflush(stderr);
        } catch (...) {
            fprintf(stderr, "logging failed\n");
            fflush(stderr);
        }
    } else {
        auto str = format(msg, color());
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
        fprintf(stderr, "%s\n", str.c_str());
        fflush(stderr);
    }
}

inline auto Logger::format(Message const &msg, bool color) -> std::string {
    auto out = std::ostringstream{};
    if (msg.loc != nullptr) {
        out << *msg.loc << ": ";
    }
    out << message_prefix_(msg.code, color) << ": " << msg.text;
    for (auto const &note : msg.notes) {
        out << "\n";
        if (note.loc() != nullptr) {
            out << *note.loc() << ": ";
        }
        out << (color ? "\033[36m"
                        "note"
                        "\033[0m"
                      : "note")
            << ": " << note.text();
    }
    return std::move(out).str();
}

inline auto Logger::message_prefix_(MessageCode code, bool color) -> std::string_view {
    auto const *prefix = color ? "\033[31m"
                                 "error"
                                 "\033[0m"
                               : "error";
    if (code < MessageCode::debug) {
        prefix = color ? "\033[32m"
                         "trace"
                         "\033[0m"
                       : "trace";
    } else if (code < MessageCode::info) {
        prefix = color ? "\033[34m"
                         "debug"
                         "\033[0m"
                       : "debug";
    } else if (code < MessageCode::warn) {
        prefix = color ? "\033[35m"
                         "info"
                         "\033[0m"
                       : "info";
    } else if (code < MessageCode::error) {
        prefix = color ? "\033[33m"
                         "warning"
                         "\033[0m"
                       : "warning";
    }
    return prefix;
}

// NOLINTBEGIN(cppcoreguidelines-macro-usage)

//! Report messages of the given type.
#define CLINGO_REPORT(p, id)                                                                                           \
    if ((p).check(::CppClingo::MessageCode::id))                                                                       \
    CppClingo::Report(p, ::CppClingo::MessageCode::id).out()

//! Report messages of the given type and location.
#define CLINGO_REPORT_LOC(p, id, loc)                                                                                  \
    if ((p).check(::CppClingo::MessageCode::id))                                                                       \
    CppClingo::Report(p, ::CppClingo::MessageCode::id, loc).out()

//! Report message of the given type given as string.
#define CLINGO_REPORT_STR(p, id, msg)                                                                                  \
    if ((p).check(::CppClingo::MessageCode::id)) {                                                                     \
        (p).print(::CppClingo::MessageCode::id, msg);                                                                  \
    }

// NOLINTEND(cppcoreguidelines-macro-usage)

//! @}

} // namespace CppClingo

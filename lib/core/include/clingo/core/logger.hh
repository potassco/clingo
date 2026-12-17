#pragma once

#include <atomic>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>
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

//! Logger to report messages to stderr or via callbacks.
//!
//! Without callbacks, messages are printed to stderr. At most the given limit
//! of info messages and warnings is printed; trace and debug messages and
//! errors do not count.
//!
//! With callbacks, the checker decides which messages are reported. Without a
//! checker, all messages are reported.
//!
//! In both cases, the log level and disabled message codes are applied first,
//! and errors are always reported.
//!
//! Checking and printing messages can happen concurrently. The callbacks have
//! to take care of concurrent calls themselves. Configuring the logger must
//! not happen concurrently with reporting messages.
class Logger {
  public:
    //! Callback to report messages.
    using Printer = std::function<void(MessageCode, std::string_view)>;
    //! Callback to decide whether a message is reported.
    using Checker = std::function<bool(MessageCode)>;
    //! Construct a logger reporting messages to stderr.
    explicit Logger(size_t limit = default_message_limit) : remaining_{limit}, color_{isatty(fileno(stderr)) == 1} {}
    //! Construct a logger reporting messages via the given callbacks.
    //!
    //! @param p the printer, which must not be empty
    //! @param c the optional checker
    explicit Logger(Printer p, Checker c = nullptr) : p_{std::move(p)}, c_{std::move(c)} {}
    Logger(Logger const &other) = delete;
    Logger(Logger &&other) = delete;
    auto operator=(Logger const &other) -> Logger & = delete;
    auto operator=(Logger &&other) -> Logger & = delete;
    ~Logger() = default;

    //! Check if a message with the given code should be reported.
    //!
    //! If this function returns true, the message has to be printed.
    [[nodiscard]] auto check(MessageCode code) -> bool;
    //! Enable or disable a message code.
    //!
    //! Note that errors cannot be disabled and are always reported.
    void enable(MessageCode code, bool enable) { disabled_[static_cast<int>(code)] = !enable; }
    //! Check if messages with the given code might be reported.
    //!
    //! Unlike check(), this function only takes the log level and disabled
    //! message codes into account.
    [[nodiscard]] auto enabled(MessageCode code) const -> bool;
    //! Whether messages are reported via callbacks instead of stderr.
    [[nodiscard]] auto has_callbacks() const -> bool { return p_ != nullptr; }
    //! Unconditionally output a message with a given code.
    void print(MessageCode code, std::string_view msg);
    //! Set the log level.
    void set_level(LogLevel level) { level_ = level; }
    //! Get a string representation of the message category.
    [[nodiscard]] auto message_prefix(MessageCode code) const -> std::string_view;
    //! Explicitly enable or disable coloring.
    //!
    //! Messages reported via a callback are never colored.
    void enable_color(bool color) { color_ = color && p_ == nullptr; }

  private:
    Printer p_;
    Checker c_;
    std::atomic<size_t> remaining_ = 0;
    LogLevel level_ = LogLevel::info;
    std::bitset<static_cast<int>(MessageCode::error) + 1> disabled_;
    bool color_ = false;
};

//! Helper class to ease logging.
class Report {
  public:
    //! Construct reporter.
    Report(Logger &p, MessageCode code) : log_(p), code_(code) { out_ << log_.message_prefix(code) << ": "; }
    //! Construct reporter with additional location information.
    template <class Loc> Report(Logger &p, MessageCode code, Loc const &loc) : log_(p), code_(code) {
        out_ << loc << ": " << log_.message_prefix(code) << ": ";
    }
    //! Destroy the reporter and output message.
    ~Report() noexcept(false) // NOLINT
    {
        log_.print(code_, out_.view());
    }
    //! Get message sink.
    [[nodiscard]] auto out() -> std::ostringstream & { return out_; }

  private:
    std::ostringstream out_;
    Logger &log_;
    MessageCode code_;
};

inline auto Logger::check(MessageCode code) -> bool {
    // report errors unconditionally
    if (code >= MessageCode::error) {
        return true;
    }
    if (!enabled(code)) {
        return false;
    }
    if (p_ != nullptr) {
        if (c_ == nullptr) {
            return true;
        }
        try {
            return c_(code);
        } catch (std::exception const &e) {
            fprintf(stderr, "checking message failed: %s\n", e.what());
            fflush(stderr);
        } catch (...) {
            fprintf(stderr, "checking message failed\n");
            fflush(stderr);
        }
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

inline auto Logger::enabled(MessageCode code) const -> bool {
    if (code >= MessageCode::error) {
        return true;
    }
    return code >= static_cast<MessageCode>(level_) && !disabled_[static_cast<int>(code)];
}

inline void Logger::print(MessageCode code, std::string_view msg) {
    if (p_ != nullptr) {
        try {
            p_(code, msg);
        } catch (std::exception const &e) {
            fprintf(stderr, "logging failed: %s\n", e.what());
            fflush(stderr);
        } catch (...) {
            fprintf(stderr, "logging failed\n");
            fflush(stderr);
        }
    } else {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
        fprintf(stderr, "%.*s\n", static_cast<int>(msg.size()), msg.data());
        fflush(stderr);
    }
}

inline auto Logger::message_prefix(MessageCode code) const -> std::string_view {
    auto const *prefix = color_ ? "\033[31m"
                                  "error"
                                  "\033[0m"
                                : "error";
    if (code < MessageCode::debug) {
        prefix = color_ ? "\033[32m"
                          "trace"
                          "\033[0m"
                        : "trace";
    } else if (code < MessageCode::info) {
        prefix = color_ ? "\033[34m"
                          "debug"
                          "\033[0m"
                        : "debug";
    } else if (code < MessageCode::warn) {
        prefix = color_ ? "\033[35m"
                          "info"
                          "\033[0m"
                        : "info";
    } else if (code < MessageCode::error) {
        prefix = color_ ? "\033[33m"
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

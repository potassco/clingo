#pragma once

#include <algorithm>
#include <cassert>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <ostream>
#include <span>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace CppClingo::Util {

//! @addtogroup util_print
//! @{

//! Create an output buffer that bears some similarities with C++'s iostreams.
//!
//! The buffer can optionally be constructed with a file handle for output.
//! Function endl() can be called to output and discard the buffer's content at
//! key points; its content will only be written if the buffer has at least
//! some fixed predefined size. Function flush() should be called to output the
//! current buffer content and flush the file.
class OutputBuffer {
  public:
    //! The value type of the buffer.
    using value_type = char;

    //! Construct the buffer with an optional file handle.
    explicit OutputBuffer(FILE *out = nullptr) : out_{out} {}

    //! Flush the buffer.
    //!
    //! This function is a noop if there is no associated file.
    void flush() {
        if (out_ != nullptr) {
            // NOTE: the data of an empty buffer can be null, which fwrite does not accept
            if (size_ > 0) {
                fwrite(buf_.data(), sizeof(char), size_, out_);
            }
            fflush(out_);
            size_ = 0;
        }
    }

    //! Write the buffer to the file if it has a predefined minimum size.
    //!
    //! Unlike std::endl, this neither outputs a newline nor flushes the file.
    //! It should be called at points where output may be written. This
    //! function is a noop if there is no associated file.
    void endl() {
        constexpr auto n = 8192;
        if (out_ != nullptr && size_ > n) {
            fwrite(buf_.data(), sizeof(char), size_, out_);
            size_ = 0;
        }
    }

    //! Get the number of bytes currently stored in the buffer.
    [[nodiscard]] auto size() const -> size_t { return static_cast<size_t>(size_); }

    //! Check if the buffer is currently empty.
    [[nodiscard]] auto empty() const -> bool { return size_ == 0; }

    //! Get a string view of the current buffer content.
    [[nodiscard]] auto view() const -> std::string_view {
        return std::string_view{buf_.data(), static_cast<size_t>(size_)};
    }

    //! Get a char span of the current buffer content.
    [[nodiscard]] auto span() -> std::span<char> { return std::span{buf_.data(), static_cast<size_t>(size_)}; }

    //! Get a string with the current buffer content.
    [[nodiscard]] auto str() const -> std::string { return std::string{buf_.data(), static_cast<size_t>(size_)}; }

    //! Get a C string with the current buffer content.
    [[nodiscard]] auto c_str() -> char const * {
        *ensure_(1) = '\0';
        return buf_.data();
    }

    //! Empty the buffer.
    auto reset() -> OutputBuffer & {
        size_ = 0;
        return *this;
    }

    //! Empty the buffer and return a vector with the previous content.
    //!
    //! The content in the vector is terminated by a null character.
    auto release() -> std::vector<char> {
        buf_.resize(size_);
        buf_.emplace_back('\0');
        auto ret = std::move(buf_);
        buf_.clear();
        size_ = 0;
        return ret;
    }

    //! Append a string to the buffer.
    void append(char const *str) {
        auto n = static_cast<std::ptrdiff_t>(std::strlen(str));
        std::copy(str, std::next(str, n), ensure_(n));
        size_ += n;
    }

    //! Append a string to the buffer.
    void append(std::string_view str) {
        auto n = static_cast<std::ptrdiff_t>(str.length());
        std::ranges::copy(str, ensure_(n));
        size_ += n;
    }

    //! Append a char to the buffer.
    void append(char c) {
        *ensure_(1) = c;
        ++size_;
    }

    //! Alias for append(char) to support std::back_inserter.
    void push_back(char c) { append(c); }

    //! Pop a char from the buffer.
    void pop() {
        assert(size_ > 0);
        --size_;
    }

    //! Append an integral to the buffer.
    //!
    //! NOTE: Booleans are excluded because std::to_chars does not support them.
    template <std::integral T>
        requires(!std::same_as<T, bool>)
    void append(T num, int base = 10) { // NOLINT(readability-magic-numbers)
        // NOTE: enough room for any integer up to 128 bits in base 2
        constexpr auto n = 256;
        auto *end = ensure_(n);
        auto res = std::to_chars(end, limit_(), num, base);
        size_ += res.ptr - end;
    }

    //! Append n bytes at the end of the buffer.
    //!
    //! Unlike reserve() of standard containers, this increases the size. The
    //! returned span should be filled by the calling code.
    auto extend(std::ptrdiff_t n) -> std::span<char> {
        auto *begin = ensure_(n);
        size_ += n;
        return {begin, std::next(begin, n)};
    }

    //! Get space for at least n more bytes without changing the size.
    //!
    //! The returned span covers all space available at the end of the buffer.
    //! Bytes written to it become part of the content with commit().
    auto spare(std::ptrdiff_t n) -> std::span<char> { return {ensure_(n), limit_()}; }

    //! Add n bytes written to the space returned by spare() to the content.
    void commit(std::ptrdiff_t n) {
        assert(n >= 0 && static_cast<size_t>(size_ + n) <= buf_.size());
        size_ += n;
    }

    //! Remove everything from the first null character among the last len bytes.
    //!
    //! @note Workaround for mp_int_string_len providing too high length values.
    void trim_zero(std::ptrdiff_t len) {
        auto sp = std::span{buf_.data(), static_cast<size_t>(size_)};
        auto ie = sp.end();
        auto ib = sp.begin() + (size_ - len);
        auto it = std::find(ib, ie, '\0');
        size_ -= ie - it;
    }

    //! Append the given integral to the buffer.
    template <std::integral T>
        requires(!std::same_as<T, bool>)
    friend auto operator<<(OutputBuffer &out, T num) -> OutputBuffer & {
        out.append(num);
        return out;
    }

    //! Append the given char to the buffer.
    friend auto operator<<(OutputBuffer &out, char c) -> OutputBuffer & {
        out.append(c);
        return out;
    }

    //! Append the given string to the buffer.
    friend auto operator<<(OutputBuffer &out, std::string_view str) -> OutputBuffer & {
        out.append(str);
        return out;
    }

    //! Append the given double to the buffer.
    friend auto operator<<(OutputBuffer &out, double value) -> OutputBuffer & {
        static constexpr std::ptrdiff_t n = 32;
        auto *begin = out.ensure_(n);
        auto *end = std::next(begin, n);
        // NOTE: the shortest representation of a double always fits
        auto res = std::to_chars(begin, end, value);
        out.size_ += std::distance(begin, res.ptr);
        return out;
    }

    //! Append the given string to the buffer.
    friend auto operator<<(OutputBuffer &out, char const *str) -> OutputBuffer & {
        out.append(str);
        return out;
    }

  private:
    auto limit_() -> char * { return std::next(buf_.data(), static_cast<std::ptrdiff_t>(buf_.size())); }

    //! Ensure that n more bytes fit and return a pointer to the end of the content.
    auto ensure_(std::ptrdiff_t n) -> char * {
        assert(n >= 0);
        // NOTE: the check is kept separate from growing so that it can be inlined
        if (static_cast<size_t>(size_ + n) > buf_.size()) [[unlikely]] {
            grow_(static_cast<size_t>(size_ + n));
        }
        return std::next(buf_.data(), size_);
    }

    //! Grow the buffer to hold at least m bytes.
    void grow_(size_t m) {
        buf_.reserve(2 * m);
        buf_.resize(buf_.capacity());
    }

    std::vector<char> buf_;
    std::ptrdiff_t size_ = 0;
    FILE *out_;
};

//! Output stream with an underlying OutputBuffer.
//!
//! The stream writes directly into the spare space of the buffer and adds the
//! written bytes to the content of the buffer when the space is used up, the
//! stream is flushed, or the output is committed. Writing directly to the
//! buffer while stream output is pending would overwrite that output.
class OutputStream : public std::ostream {
  public:
    //! Construct the buffer with an optional file handle.
    explicit OutputStream(FILE *out) : std::ostream{nullptr}, buf_{out} { rdbuf(&buf_); }

    //! Get the underlying buffer after committing pending output.
    //!
    //! Before the returned buffer is used again after further output through
    //! the stream, the output has to be committed.
    auto buffer() -> OutputBuffer & {
        commit();
        return buf_.buffer();
    }

    //! Add pending output of the stream to the content of the buffer.
    void commit() { buf_.commit(); }

  private:
    class Streambuf : public std::streambuf {
      public:
        explicit Streambuf(FILE *out) : buf_{out} {}
        auto buffer() -> OutputBuffer & { return buf_; }

        //! Add the output in the put area to the buffer and close the area.
        void commit() {
            if (pbase() != nullptr) {
                buf_.commit(pptr() - pbase());
                setp(nullptr, nullptr);
            }
        }

      protected:
        auto overflow(int ch) -> int override {
            commit();
            buf_.endl();
            if (ch != traits_type::eof()) {
                // NOTE: the put area is reopened with a minimum size to avoid frequent calls
                constexpr auto n = 1024;
                auto spare = buf_.spare(n);
                setp(spare.data(), std::to_address(spare.end()));
                *pptr() = traits_type::to_char_type(ch);
                pbump(1);
            }
            return traits_type::not_eof(ch);
        }

        auto sync() -> int override {
            commit();
            buf_.flush();
            return 0;
        }

      private:
        OutputBuffer buf_;
    };

    Streambuf buf_;
};

namespace Detail {

//! Helper to print an object.
struct PrintSelf {
    //! Print the given object.
    template <class Out> void operator()(Out &out, auto const &x) { out << x; }
};

//! Helper to print a range with a separator and a function printing elements.
template <class It, class F> struct PrintRange {
    //! The beginning of the range.
    It first;
    //! The end of the range.
    It last;
    //! The separator.
    char const *sep;
    //! The function printing an element.
    [[no_unique_address]] F fun;

    //! Output the range.
    template <class Out> friend auto operator<<(Out &out, PrintRange rng) -> Out & {
        if (rng.first != rng.last) {
            rng.fun(out, *rng.first);
            for (++rng.first; rng.first != rng.last; ++rng.first) {
                out << rng.sep;
                rng.fun(out, *rng.first);
            }
        }
        return out;
    }
};

//! Deduction guide storing the function by value.
template <class It, class F> PrintRange(It, It, char const *, F) -> PrintRange<It, F>;

//! Helper to print a string in quotes.
struct PrintQuoted {
    //! The string to print.
    std::string_view str;
    //! Whether to print the string as part of a format string.
    bool fstring;

    //! Output the quoted string.
    template <class Out> friend auto operator<<(Out &out, PrintQuoted x) -> Out & {
        if (!x.fstring) {
            out << '"';
        }
        for (auto c : x.str) {
            if (c == '\\') {
                out << "\\\\";
            } else if (x.fstring && c == '{') {
                out << "{{";
            } else if (x.fstring && c == '}') {
                out << "}}";
            } else if (c == '\n') {
                out << "\\n";
            } else if (c == '\t') {
                out << "\\t";
            } else if (c == '\r') {
                out << "\\r";
            } else if (c == '"') {
                out << "\\\"";
            } else if (auto u = static_cast<unsigned char>(c); u < 0x20 || u == 0x7F) { // NOLINT
                // NOTE: other control characters are escaped to keep the output readable and parsable
                constexpr auto digits = std::string_view{"0123456789abcdef"};
                out << "\\u{";
                if (u >= 0x10) { // NOLINT
                    out << digits[u >> 4U];
                }
                out << digits[u & 0xFU] << '}'; // NOLINT
            } else {
                out << c;
            }
        }
        if (!x.fstring) {
            out << '"';
        }
        return out;
    }
};

//! Helper to print a character a fixed number of times.
struct PrintFill {
    //! The number of characters.
    size_t n;
    //! The character.
    char c;

    //! Output the characters.
    friend auto operator<<(OutputBuffer &out, PrintFill x) -> OutputBuffer & {
        std::ranges::fill(out.extend(static_cast<std::ptrdiff_t>(x.n)), x.c);
        return out;
    }
};

} // namespace Detail

// NOTE: The helpers below refer to their arguments instead of copying them.
// They are meant to be used within the expression printing them, like in
// `out << p_range(vec)`.

//! Print a range with a separator using the given function to print elements.
template <class T, class F> auto p_range(T const &rng, char const *sep, F &&fun) {
    using std::begin, std::end;
    return Detail::PrintRange{begin(rng), end(rng), sep, std::forward<F>(fun)};
}

//! Print a range separated by comma.
template <class T> auto p_range(T const &rng) {
    return p_range(rng, ",", Detail::PrintSelf{});
}

//! Print a range separated by comma using the given function to print elements.
template <class T, class F> auto p_range(T const &rng, F &&fun) {
    return p_range(rng, ",", std::forward<F>(fun));
}

//! Print a range with a separator.
template <class T> auto p_range(T const &rng, char const *sep) {
    return p_range(rng, sep, Detail::PrintSelf{});
}

//! Quote and print the given string.
//!
//! This is the inverse of unquote(). If fstring is true, braces are doubled
//! instead of adding quotes.
inline auto p_quoted(std::string_view str, bool fstring = false) {
    return Detail::PrintQuoted{str, fstring};
}

//! Print the given character n times to an output buffer.
inline auto p_fill(size_t n, char c = ' ') {
    return Detail::PrintFill{n, c};
}

//! @}

} // namespace CppClingo::Util

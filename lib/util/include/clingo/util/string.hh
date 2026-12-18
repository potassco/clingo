#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace CppClingo::Util {

// NOLINTBEGIN(readability-magic-numbers)

//! Count the code points of a UTF-8 encoded string.
[[nodiscard]] inline auto utf8_length(std::string_view str) -> size_t {
    // NOTE: continuation bytes have form 10xxxxxx
    return static_cast<size_t>(
        std::ranges::count_if(str, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

//! Check whether the given code point can be encoded in UTF-8.
//!
//! Surrogates are reserved for UTF-16 and cannot be encoded in UTF-8.
[[nodiscard]] constexpr auto valid_code_point(uint32_t cp) -> bool {
    return cp <= 0x10FFFF && (cp < 0xD800 || cp > 0xDFFF);
}

//! Write the UTF-8 encoding of the given code point advancing the output iterator.
void encode_utf8(uint32_t cp, auto &out) {
    if (!valid_code_point(cp)) {
        throw std::invalid_argument("invalid unicode code point");
    }
    if (cp <= 0x7F) {
        *out++ = static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        *out++ = static_cast<char>(0xC0 | (cp >> 6));
        *out++ = static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        *out++ = static_cast<char>(0xE0 | (cp >> 12));
        *out++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        *out++ = static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        *out++ = static_cast<char>(0xF0 | (cp >> 18));
        *out++ = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        *out++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        *out++ = static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// NOLINTEND(readability-magic-numbers)

//! Convert a UTF-8 encoded string to a path.
//!
//! The path cannot be constructed from the string directly because narrow
//! strings are taken to be in the native encoding, which is not UTF-8 on
//! Windows.
[[nodiscard]] inline auto utf8_path(std::string_view str) -> std::filesystem::path {
    return std::filesystem::path{std::u8string{str.begin(), str.end()}};
}

//! Get the UTF-8 encoding of a path.
[[nodiscard]] inline auto path_utf8(std::filesystem::path const &path) -> std::string {
    auto str = path.u8string();
    return std::string{str.begin(), str.end()};
}

namespace Detail {

// NOLINTBEGIN(readability-magic-numbers)

//! Get the value of a hexadecimal digit.
inline auto hex_val(char c) -> uint32_t {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    throw std::invalid_argument("invalid hex character");
}

//! Parse the braced hex digits of a unicode escape advancing the output iterator.
//!
//! Returns an iterator to the closing brace.
auto parse_unicode_escape(auto it, auto ie, auto &out) {
    uint32_t cp = 0;
    if (it == ie || *it != '{') {
        throw std::runtime_error("expected '{' at the beginning of unicode escape");
    }
    size_t count = 0;
    for (++it; it != ie; ++it, ++count) {
        if (*it == '}') {
            if (count == 0) {
                throw std::runtime_error("expected at least one hex digit in unicode escape");
            }
            encode_utf8(cp, out);
            return it;
        }
        if (count >= 6) {
            throw std::runtime_error("too many hex digits in unicode escape");
        }
        cp = (cp << 4) | hex_val(*it);
    }
    throw std::runtime_error("expected '}' at the end of unicode escape");
}

// NOLINTEND(readability-magic-numbers)

} // namespace Detail

//! @addtogroup util_string
//! @{

//! Unquote a string writing the result to the given output iterator.
//!
//! Supports the escape sequences \\n, \\t, \\r, \\\\, \\", and \\u{...} with
//! up to six hex digits. If fstring is true, braces have to be doubled.
//! Throws std::runtime_error or std::invalid_argument on invalid input.
//! Returns the output iterator past the last written character.
auto unquote(std::string_view in, auto out, bool fstring = false) {
    auto escape = '\0';
    for (auto it = in.begin(), ie = in.end(); it != ie; it = std::next(it)) {
        char c = *it;
        if (escape == '{' || escape == '}') {
            if (c == escape) {
                *out++ = escape;
            } else {
                throw std::runtime_error("expected brace");
            }
            escape = '\0';
        } else if (escape == '\\') {
            switch (c) {
                case 'u': {
                    it = Detail::parse_unicode_escape(std::next(it), ie, out);
                    break;
                }
                case 'n': {
                    *out++ = '\n';
                    break;
                }
                case 't': {
                    *out++ = '\t';
                    break;
                }
                case 'r': {
                    *out++ = '\r';
                    break;
                }
                case '\\': {
                    *out++ = '\\';
                    break;
                }
                case '"': {
                    *out++ = '"';
                    break;
                }
                default: {
                    throw std::runtime_error("invalid escape sequence");
                }
            }
            escape = '\0';
        } else if (c == '\\' || (fstring && (c == '{' || c == '}'))) {
            escape = c;
        } else {
            *out++ = c;
        }
    }
    if (escape != '\0') {
        throw std::runtime_error("incomplete escape sequence");
    }
    return out;
}

//! @}

} // namespace CppClingo::Util

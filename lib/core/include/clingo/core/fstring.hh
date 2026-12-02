#pragma once

#include <clingo/core/symbol.hh>

#include <clingo/util/hash.hh>
#include <clingo/util/print.hh>

#include <cstdint>
#include <vector>

namespace CppClingo {

//! @addtogroup core
//! @{

//! Format specification for a field.
struct FormatSpec {
    //! Enumeration of conversion options.
    //!
    //! If the string representation of a symbol is used, clingo strings are
    //! printed without quotes and with special characters.
    enum class Conversion : uint8_t {
        str = 0,  //!< Use the string representation of a symbol.
        repr = 1, //!< Use the clingo representation of a symbol.
    };

    //! The alignment options.
    enum class Align : uint8_t {
        none,   //!< No alignment specified (see defaults below).
        left,   //!< Use left alignment (default for non-numbers).
        right,  //!< Use right alignment (default for numbers).
        number, //!< Use number alignment (sign to the left/number to the right).
        center, //!< Use center alignment.
    };

    //! The sign options.
    enum class Sign : uint8_t {
        plus,  //!< Use an explicit plus sign for positive numbers.
        minus, //!< Use a minus sign for negative numbers only (default).
        space, //!< Use a space for positive numbers.
    };

    //! Enumeration of grouping options.
    enum class Grouping : uint8_t {
        none,       //!< Do not use thousands separator (default).
        comma,      //!< Use comma as thousands separator.
        underscore, //!< Use underscore as thousands separator.
    };

    //! Enumeration of type options.
    enum class Type : uint8_t {
        character, //!< Output the character with the given integer code.
        binary,    //!< Output an integer in binary format.
        octal,     //!< Output an integer in octal format.
        decimal,   //!< Output an integer in decimal format.
        hex_lower, //!< Output an integer in hexadecimal format with lower-case letters.
        hex_upper, //!< Output an integer in hexadecimal format with upper-case letters.
        locale,    //!< Output an integer using the locale's conventions.
        string,    //!< Output symbol using their default string representation (default).
    };

    //! Construct a default format specification.
    FormatSpec() = default;
    //! Parse a format specification from a string.
    //!
    //! The string is the part of a field following its variable and has the
    //! following syntax:
    //!
    //! @code
    //! spec       ::= accessor* ["!" conversion] [":" [[fill] align] [sign] ["#"] ["0"] [width] [grouping] [type]]
    //! accessor   ::= "." <lower-case letters or underscores> | "[" <unsigned number> "]"
    //! conversion ::= "s" | "r"
    //! fill       ::= <printable ASCII character>
    //! align      ::= "<" | ">" | "=" | "^"
    //! sign       ::= "+" | "-" | " "
    //! width      ::= <unsigned number>
    //! grouping   ::= "," | "_"
    //! type       ::= "b" | "c" | "d" | "o" | "x" | "X" | "n" | "s"
    //! @endcode
    //!
    //! Grouping cannot be combined with types `c` and `n`, and commas cannot
    //! be combined with types `b`, `o`, `x`, and `X`.
    //!
    //! Formatting a symbol fails if it is not a number but the
    //! specification contains a sign, the alternate form, grouping, number
    //! alignment, or a type other than `s`.
    [[nodiscard]] static auto build(SymbolStore &store, std::string_view str) -> std::optional<FormatSpec>;

    //! Compare two format specifications for equality.
    friend auto operator==(FormatSpec const &a, FormatSpec const &b) -> bool = default;
    //! Compare two format specifications.
    friend auto operator<=>(FormatSpec const &a, FormatSpec const &b) -> std::strong_ordering = default;
    //! Output the format specification to a stream.
    friend auto operator<<(std::ostream &out, FormatSpec const &spec) -> std::ostream &;
    //! Output the format specification to a stream.
    friend auto operator<<(Util::OutputBuffer &out, FormatSpec const &spec) -> Util::OutputBuffer &;
    //! Compute the hash of the format specification.
    [[nodiscard]] auto hash() const -> size_t {
        return Util::value_hash_combine(accessors, width, fill, type, grouping, conversion, align, sign, alternate_form,
                                        zero);
    }

    //! The vector of accessors.
    //!
    //! One can for example use `[0].name` to refer to `g` in the term
    //! `f(g(1),2)`.
    std::vector<std::variant<SharedString, size_t>> accessors;
    //! The width of the field.
    uint32_t width = 0;
    //! The fill character for padding if the field is wider than the content.
    std::optional<char> fill;
    //! The type of the field.
    Type type = Type::string;
    //! The grouping option.
    Grouping grouping = Grouping::none;
    //! The conversion option.
    Conversion conversion = Conversion::str;
    //! The alignment of the field.
    Align align = Align::none;
    //! The sign option.
    Sign sign = Sign::minus;
    //! Whether to use the alternate form.
    bool alternate_form = false;
    //! Whether to pad with zeros.
    //!
    //! Without explicit fill character, zeros are used for padding. Without
    //! explicit alignment, numbers are padded after their sign.
    bool zero = false;
};

//! A buffer to build strings from format string fields.
//!
//! The buffer keeps its memory between uses to avoid allocations when
//! formatting repeatedly.
class FormatBuffer {
  public:
    //! Clear the buffer.
    void reset() { buf_.reset(); }
    //! Append a string as is.
    void append(std::string_view str) { buf_.append(str); }
    //! Apply the accessors of the specification to the symbol and append the
    //! result formatted according to the specification.
    //!
    //! Returns false if an accessor does not apply to the symbol or a number
    //! is not a valid character code.
    [[nodiscard]] auto append(Symbol sym, FormatSpec const &spec) -> bool;
    //! Get the string built so far.
    [[nodiscard]] auto view() const -> std::string_view { return buf_.view(); }

  private:
    Util::OutputBuffer buf_;
    Util::OutputBuffer tmp_;
};

//! @}

} // namespace CppClingo

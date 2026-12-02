#include <clingo/core/fstring.hh>

#include <clingo/util/string.hh>
#include <clingo/util/type_traits.hh>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <iterator>
#include <locale>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace CppClingo {

namespace {

auto is_digit(char c) -> bool {
    return '0' <= c && c <= '9';
}

auto is_ascii(char c) -> bool {
    return c >= 0x20 && c <= 0x7E; // NOLINT
}

auto match_pred(std::string_view &sv, auto pred) {
    auto ib = sv.begin(); // NOLINT
    auto it = std::ranges::find_if_not(sv, pred);
    sv.remove_prefix(std::distance(ib, it));
    return std::string_view{ib, it};
}

//! Match an identifier like the lexer, i.e., [_']*[a-z]['A-Za-z0-9_]*.
auto match_identifier(std::string_view &sv) -> std::string_view {
    auto rest = sv;
    match_pred(rest, [](char c) { return c == '_' || c == '\''; });
    if (rest.empty() || rest.front() < 'a' || 'z' < rest.front()) {
        return {};
    }
    match_pred(rest, [](char c) {
        return ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || is_digit(c) || c == '_' || c == '\'';
    });
    auto id = sv.substr(0, sv.size() - rest.size());
    sv = rest;
    return id;
}

auto match_char(std::string_view &sv, char c) -> bool {
    if (sv.starts_with(c)) {
        sv.remove_prefix(1);
        return true;
    }
    return false;
}

template <class T> auto match_num(std::string_view &sv) -> std::optional<T> {
    if (sv.empty()) {
        return std::nullopt;
    }
    if (is_digit(sv.front())) {
        auto ret = T{};
        auto const *ib = sv.data();
        auto const *ie = std::next(ib, std::ssize(sv));
        auto [it, ec] = std::from_chars(ib, ie, ret);
        if (ec != std::errc{}) {
            return std::nullopt;
        }
        sv.remove_prefix(std::distance(ib, it));
        return ret;
    }
    return std::nullopt;
}

auto is_align(char c) -> std::optional<FormatSpec::Align> {
    if (c == '<') {
        return FormatSpec::Align::left;
    }
    if (c == '>') {
        return FormatSpec::Align::right;
    }
    if (c == '=') {
        return FormatSpec::Align::number;
    }
    if (c == '^') {
        return FormatSpec::Align::center;
    }
    return std::nullopt;
}

auto to_string(FormatSpec::Align x) -> std::string_view {
    switch (x) {
        case FormatSpec::Align::left: {
            return "<";
        }
        case FormatSpec::Align::right: {
            return ">";
        }
        case FormatSpec::Align::center: {
            return "^";
        }
        case FormatSpec::Align::number: {
            return "=";
        }
        default: {
            return "";
        }
    }
}

auto to_string(FormatSpec::Type x) -> std::string_view {
    switch (x) {
        case FormatSpec::Type::character: {
            return "c";
        }
        case FormatSpec::Type::binary: {
            return "b";
        }
        case FormatSpec::Type::octal: {
            return "o";
        }
        case FormatSpec::Type::decimal: {
            return "d";
        }
        case FormatSpec::Type::hex_lower: {
            return "x";
        }
        case FormatSpec::Type::hex_upper: {
            return "X";
        }
        case FormatSpec::Type::locale: {
            return "n";
        }
        default: {
            return "";
        }
    }
}

auto to_string(FormatSpec::Sign x) -> std::string_view {
    switch (x) {
        case FormatSpec::Sign::plus: {
            return "+";
        }
        case FormatSpec::Sign::space: {
            return " ";
        }
        default: {
            return "";
        }
    }
}

auto to_string(FormatSpec::Grouping x) -> std::string_view {
    switch (x) {
        case FormatSpec::Grouping::comma: {
            return ",";
        }
        case FormatSpec::Grouping::underscore: {
            return "_";
        }
        default: {
            return "";
        }
    }
}

auto to_string(FormatSpec::Conversion x) -> std::string_view {
    if (x == FormatSpec::Conversion::repr) {
        return "!r";
    }
    return "";
}

template <class T> auto print_spec(T &out, FormatSpec const &spec) -> T & {
    for (auto const &x : spec.accessors) {
        std::visit(
            [&out]<class U>(U const &acc) {
                if constexpr (Util::is_among<U, size_t>) {
                    out << "[" << acc << "]";
                } else {
                    static_assert(Util::is_among<U, SharedString>);
                    out << "." << *acc;
                }
            },
            x);
    }
    out << to_string(spec.conversion);
    if (spec.fill || spec.align != FormatSpec::Align::none || spec.sign != FormatSpec::Sign::minus ||
        spec.alternate_form || spec.zero || spec.width > 0 || spec.grouping != FormatSpec::Grouping::none ||
        spec.type != FormatSpec::Type::string) {
        out << ":";
        if (spec.fill) {
            out << *spec.fill;
        }
        out << to_string(spec.align) << to_string(spec.sign);
        if (spec.alternate_form) {
            out << "#";
        }
        if (spec.zero) {
            out << "0";
        }
        if (spec.width > 0) {
            out << std::to_string(spec.width);
        }
        out << to_string(spec.grouping) << to_string(spec.type);
    }
    return out;
}

//! Get the fill character for padding.
auto fill_char(FormatSpec const &spec) -> char {
    return spec.fill.value_or(spec.zero ? '0' : ' ');
}

auto align(Util::OutputBuffer &out, std::string_view str, FormatSpec const &spec,
           FormatSpec::Align def = FormatSpec::Align::left) {
    auto fill = [&](size_t padding) {
        std::ranges::fill_n(std::back_inserter(out), static_cast<ptrdiff_t>(padding), fill_char(spec));
    };
    // NOTE: the width is measured in code points
    if (auto length = spec.width > 0 ? Util::utf8_length(str) : 0; length < spec.width) {
        auto padding = spec.width - length;
        switch (spec.align == FormatSpec::Align::none ? def : spec.align) {
            case FormatSpec::Align::center: {
                auto left = padding / 2;
                auto right = padding - left;
                fill(left);
                out << str;
                fill(right);
                break;
            }
            // NOTE: numbers have already been padded after their sign
            case FormatSpec::Align::number:
            case FormatSpec::Align::right: {
                fill(padding);
                out << str;
                break;
            }
            default: {
                out << str;
                fill(padding);
                break;
            }
        }
    } else {
        out << str;
    }
}

//! Separator and group sizes to group digits.
//!
//! The sizes are given from right to left as by std::numpunct::grouping():
//! the last size repeats and non-positive sizes or CHAR_MAX stop grouping.
struct DigitGrouping {
    char sep = ',';
    std::string_view sizes;
};

//! Get the grouping of the user's locale.
auto locale_grouping() -> DigitGrouping {
    thread_local auto const res = [] {
        auto loc = std::locale::classic();
        try {
            loc = std::locale{""};
        } catch (std::runtime_error const &) {
            // NOTE: invalid locales in the environment fall back to the classic locale
            loc = std::locale::classic();
        }
        auto const &facet = std::use_facet<std::numpunct<char>>(loc);
        return std::pair{facet.thousands_sep(), facet.grouping()};
    }();
    return {res.first, res.second};
}

//! Get the grouping for the given specification.
auto digit_grouping(FormatSpec const &spec) -> DigitGrouping {
    if (spec.type == FormatSpec::Type::locale) {
        return locale_grouping();
    }
    // NOTE: like in Python, digits of non-decimal numbers are grouped by four
    auto four = spec.type == FormatSpec::Type::binary || spec.type == FormatSpec::Type::octal ||
                spec.type == FormatSpec::Type::hex_lower || spec.type == FormatSpec::Type::hex_upper;
    switch (spec.grouping) {
        case FormatSpec::Grouping::comma: {
            return {',', "\3"};
        }
        case FormatSpec::Grouping::underscore: {
            return {'_', four ? "\4" : "\3"};
        }
        default: {
            return {};
        }
    }
}

//! Call the given function with the sizes of the groups of the given number of digits from right to left.
void for_each_group(DigitGrouping const &grp, size_t digits, auto fun) {
    for (size_t i = 0; digits > 0;) {
        auto size = grp.sizes.empty() ? 0 : grp.sizes[std::min(i, grp.sizes.size() - 1)];
        if (size <= 0 || size == CHAR_MAX || std::cmp_greater_equal(size, digits)) {
            fun(digits);
            return;
        }
        fun(static_cast<size_t>(size));
        digits -= static_cast<size_t>(size);
        ++i;
    }
}

//! Get the length of the given number of digits after grouping.
auto grouped_length(DigitGrouping const &grp, size_t digits) -> size_t {
    auto groups = size_t{0};
    for_each_group(grp, digits, [&groups]([[maybe_unused]] size_t size) { ++groups; });
    return digits + (groups > 0 ? groups - 1 : 0);
}

//! Group the digits at the end of the buffer starting at the given position.
void group_digits(Util::OutputBuffer &buf, size_t start, DigitGrouping const &grp) {
    auto digits = buf.size() - start;
    auto length = grouped_length(grp, digits);
    if (length == digits) {
        return;
    }
    buf.extend(static_cast<ptrdiff_t>(length - digits));
    auto span = buf.span();
    auto src = std::next(span.begin(), static_cast<ptrdiff_t>(start + digits));
    auto dst = span.end();
    auto first = true;
    for_each_group(grp, digits, [&](size_t size) {
        if (!first) {
            *--dst = grp.sep;
        }
        first = false;
        for (size_t j = 0; j < size; ++j) {
            *--dst = *--src;
        }
    });
}

auto append_chr(Util::OutputBuffer &buf, Number const &num) -> bool {
    auto cp = num.as_int();
    // NOLINTNEXTLINE(readability-magic-numbers)
    if (!cp.has_value() || *cp < 0 || *cp > 0x10FFFF || (*cp >= 0xD800 && *cp <= 0xDFFF)) {
        return false;
    }
    auto out = std::back_inserter(buf);
    Util::encode_utf8(static_cast<uint32_t>(*cp), out);
    return true;
}

//! Append the digits of the absolute value of the number.
void append_digits(Util::OutputBuffer &buf, Number const &num, FormatSpec const &spec) {
    auto start = buf.size();
    switch (spec.type) {
        case FormatSpec::Type::binary: {
            append(buf, num < 0 ? abs(num) : num, 2);
            break;
        }
        case FormatSpec::Type::octal: {
            append(buf, num < 0 ? abs(num) : num, 8); // NOLINT
            break;
        }
        case FormatSpec::Type::hex_lower:
        case FormatSpec::Type::hex_upper: {
            append(buf, num < 0 ? abs(num) : num, 16); // NOLINT
            auto upper = spec.type == FormatSpec::Type::hex_upper;
            auto digits = buf.span().subspan(start);
            std::ranges::transform(digits, digits.begin(), [upper](char c) {
                auto u = static_cast<unsigned char>(c);
                return static_cast<char>(upper ? std::toupper(u) : std::tolower(u));
            });
            break;
        }
        default: {
            append(buf, num < 0 ? abs(num) : num, 10); // NOLINT
            break;
        }
    }
}

//! Get the prefix of the alternate form.
auto alternate_prefix(FormatSpec const &spec) -> std::string_view {
    if (!spec.alternate_form) {
        return "";
    }
    switch (spec.type) {
        case FormatSpec::Type::binary: {
            return "0b";
        }
        case FormatSpec::Type::octal: {
            return "0o";
        }
        case FormatSpec::Type::hex_lower: {
            return "0x";
        }
        case FormatSpec::Type::hex_upper: {
            return "0X";
        }
        default: {
            return "";
        }
    }
}

auto access(Symbol val, std::vector<std::variant<SharedString, size_t>> const &accessors) -> std::optional<Symbol> {
    auto sym = std::optional<Symbol>{val};
    for (auto const &acc : accessors) {
        sym = std::visit(
            [&sym]<class T>(T const &x) -> std::optional<Symbol> {
                if constexpr (Util::matches<T, size_t>) {
                    if (sym->type() == SymbolType::function || sym->type() == SymbolType::tuple) {
                        if (auto args = sym->args(); x < args.size()) {
                            return args[x];
                        }
                    }
                    return std::nullopt;
                } else {
                    static_assert(Util::matches<T, SharedString>);
                    if (x == "name") {
                        if (sym->type() == SymbolType::function) {
                            return SymbolStore::str_ref(sym->name());
                        }
                    }
                    return std::nullopt;
                }
            },
            acc);
        if (!sym) {
            return std::nullopt;
        }
    }
    return sym;
}

} // namespace

auto FormatSpec::build(SymbolStore &store, std::string_view str) -> std::optional<FormatSpec> {
    auto ret = FormatSpec{};

    // parse accessors
    while (true) {
        if (match_char(str, '.')) {
            auto id = match_identifier(str);
            if (id.empty()) {
                return std::nullopt;
            }
            ret.accessors.emplace_back(store.string(id));
        } else if (match_char(str, '[')) {
            if (auto n = match_num<size_t>(str)) {
                ret.accessors.emplace_back(*n);
            } else {
                return std::nullopt;
            }
            if (!match_char(str, ']')) {
                return std::nullopt;
            }
        } else {
            break;
        }
    }
    // parse conversion
    if (match_char(str, '!')) {
        if (match_char(str, 's')) {
            ret.conversion = Conversion::str;
        } else if (match_char(str, 'r')) {
            ret.conversion = Conversion::repr;
        } else {
            return std::nullopt;
        }
    }
    // spec
    if (match_char(str, ':')) {
        // align
        if (!str.empty()) {
            if (auto a = str.size() > 1 ? is_align(str[1]) : std::nullopt) {
                if (!is_ascii(str[0])) {
                    return std::nullopt;
                }
                ret.fill = str[0];
                ret.align = *a;
                str.remove_prefix(2);
            } else if (auto a = is_align(str.front())) {
                ret.align = *a;
                str.remove_prefix(1);
            }
        }
        // sign
        if (match_char(str, '+')) {
            ret.sign = Sign::plus;
        } else if (match_char(str, '-')) {
            ret.sign = Sign::minus;
        } else if (match_char(str, ' ')) {
            ret.sign = Sign::space;
        }
        // alternate form
        if (match_char(str, '#')) {
            ret.alternate_form = true;
        }
        // zero padding
        if (match_char(str, '0')) {
            ret.zero = true;
        }
        // width
        if (!str.empty() && is_digit(str.front())) {
            if (auto num = match_num<uint32_t>(str)) {
                ret.width = *num;
            } else {
                return std::nullopt;
            }
        }
        // grouping
        if (match_char(str, ',')) {
            ret.grouping = Grouping::comma;
        } else if (match_char(str, '_')) {
            ret.grouping = Grouping::underscore;
        }
        // type
        if (match_char(str, 'b')) {
            ret.type = Type::binary;
        } else if (match_char(str, 'c')) {
            ret.type = Type::character;
        } else if (match_char(str, 'd')) {
            ret.type = Type::decimal;
        } else if (match_char(str, 'o')) {
            ret.type = Type::octal;
        } else if (match_char(str, 'x')) {
            ret.type = Type::hex_lower;
        } else if (match_char(str, 'X')) {
            ret.type = Type::hex_upper;
        } else if (match_char(str, 'n')) {
            ret.type = Type::locale;
        } else if (match_char(str, 's')) {
            ret.type = Type::string;
        }
        // NOTE: like in Python, characters do not support signs and the alternate form
        if (ret.type == Type::character && (ret.sign != Sign::minus || ret.alternate_form)) {
            return std::nullopt;
        }
        // NOTE: like in Python, grouping is not supported for some types
        if (ret.grouping != Grouping::none &&
            (ret.type == Type::character || ret.type == Type::locale ||
             (ret.grouping == Grouping::comma && ret.type != Type::decimal && ret.type != Type::string))) {
            return std::nullopt;
        }
    }
    if (!str.empty()) {
        return std::nullopt;
    }
    return ret;
}

auto operator<<(std::ostream &out, FormatSpec const &spec) -> std::ostream & {
    return print_spec(out, spec);
}

auto operator<<(Util::OutputBuffer &out, FormatSpec const &spec) -> Util::OutputBuffer & {
    return print_spec(out, spec);
}
auto FormatBuffer::append(Symbol sym, FormatSpec const &spec) -> bool {
    auto const val = access(sym, spec.accessors);
    if (!val) {
        return false;
    }
    if (val->type() == SymbolType::number) {
        auto const &num = val->num();
        tmp_.reset();
        if (spec.type == FormatSpec::Type::character) {
            if (!append_chr(tmp_, num)) {
                return false;
            }
            // NOTE: like in Python, characters are aligned like numbers
            align(buf_, tmp_.view(), spec, FormatSpec::Align::right);
            return true;
        }
        // sign and prefix
        if (num < 0) {
            tmp_.append('-');
        } else if (spec.sign == FormatSpec::Sign::plus) {
            tmp_.append('+');
        } else if (spec.sign == FormatSpec::Sign::space) {
            tmp_.append(' ');
        }
        tmp_.append(alternate_prefix(spec));
        auto start = tmp_.size();
        auto align_num = spec.align == FormatSpec::Align::none && spec.zero ? FormatSpec::Align::number : spec.align;
        // digits padded with zeros to fill the width
        append_digits(tmp_, num, spec);
        auto grp = digit_grouping(spec);
        // NOTE: like in Python, padding zeros after the sign are grouped, too
        if (align_num == FormatSpec::Align::number && fill_char(spec) == '0' && start < spec.width) {
            auto digits = tmp_.size() - start;
            auto padded = digits;
            while (grouped_length(grp, padded) < spec.width - start) {
                ++padded;
            }
            tmp_.extend(static_cast<ptrdiff_t>(padded - digits));
            auto span = tmp_.span().subspan(start);
            std::ranges::copy_backward(span.first(digits), span.end());
            std::ranges::fill(span.first(padded - digits), '0');
        }
        group_digits(tmp_, start, grp);
        // padding after the sign
        if (align_num == FormatSpec::Align::number && tmp_.size() < spec.width) {
            auto padding = spec.width - tmp_.size();
            auto digits = tmp_.size() - start;
            tmp_.extend(static_cast<ptrdiff_t>(padding));
            auto span = tmp_.span().subspan(start);
            std::ranges::copy_backward(span.first(digits), span.end());
            std::ranges::fill(span.first(padding), fill_char(spec));
        }
        align(buf_, tmp_.view(), spec, FormatSpec::Align::right);
        return true;
    }
    // NOTE: like in Python, number options do not apply to other symbols
    if (spec.type != FormatSpec::Type::string || spec.sign != FormatSpec::Sign::minus || spec.alternate_form ||
        spec.grouping != FormatSpec::Grouping::none || spec.align == FormatSpec::Align::number) {
        return false;
    }
    if (val->type() == SymbolType::string && spec.conversion == FormatSpec::Conversion::str) {
        align(buf_, val->str().view(), spec);
        return true;
    }
    tmp_.reset();
    tmp_ << *val;
    align(buf_, tmp_.view(), spec);
    return true;
}

} // namespace CppClingo

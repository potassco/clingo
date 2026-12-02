#include <clingo/core/fstring.hh>

#include <clingo/util/string.hh>
#include <clingo/util/type_traits.hh>

#include <algorithm>
#include <cctype>
#include <iterator>
#include <locale>
#include <ranges>
#include <utility>

namespace CppClingo {

namespace {

auto is_alpha_or_underscore(char c) -> bool {
    return ('a' <= c && c <= 'z') || c == '_';
}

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

auto insert_sep(Util::OutputBuffer &tmp, size_t start, char sep, FormatSpec::Type type) {
    auto digits = tmp.size() - start;
    // NOTE: like in Python, digits of non-decimal numbers are grouped by four
    int width = type == FormatSpec::Type::binary || type == FormatSpec::Type::octal ||
                        type == FormatSpec::Type::hex_lower || type == FormatSpec::Type::hex_upper
                    ? 4
                    : 3;
    if (std::cmp_less_equal(digits, width)) {
        return;
    }
    auto seps = (digits - 1) / width;
    tmp.extend(static_cast<ptrdiff_t>(seps));

    auto span = tmp.span();
    auto jt = span.rbegin();
    int group = -1;
    for (char c : std::views::reverse(span.subspan(start, digits))) {
        if (++group == width) {
            *jt++ = sep;
            group = 0;
        }
        *jt++ = c;
    }
}

auto insert_prefix(Util::OutputBuffer &buf, size_t &start, std::string_view prefix) {
    size_t digits = buf.size() - start;
    buf.extend(std::ssize(prefix));
    auto span = buf.span();
    auto num = span.subspan(start, digits);
    std::ranges::copy_backward(num, buf.span().end());
    std::ranges::copy(prefix, num.begin());
    start += prefix.size();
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

auto append_num(Util::OutputBuffer &buf, Number const &num, FormatSpec const &spec) -> void {
    if (spec.sign == FormatSpec::Sign::space && num >= 0) {
        buf.append(' ');
    }
    if (spec.sign == FormatSpec::Sign::plus && num >= 0) {
        buf.append('+');
    }
    switch (spec.type) {
        case FormatSpec::Type::binary: {
            append(buf, num, 2);
            break;
        }
        case FormatSpec::Type::octal: {
            append(buf, num, 8); // NOLINT
            break;
        }
        case FormatSpec::Type::hex_lower: {
            append(buf, num, 16); // NOLINT
            auto span = buf.span();
            std::ranges::transform(span, span.begin(), [](char c) {
                return static_cast<char>(static_cast<unsigned char>(std::tolower(c)));
            });
            break;
        }
        case FormatSpec::Type::hex_upper: {
            append(buf, num, 16); // NOLINT
            auto span = buf.span();
            std::ranges::transform(span, span.begin(), [](char c) {
                return static_cast<char>(static_cast<unsigned char>(std::toupper(c)));
            });
            break;
        }
        default: {
            append(buf, num, 10); // NOLINT
            break;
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
            auto id = match_pred(str, is_alpha_or_underscore);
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
        tmp_.reset();
        if (spec.type == FormatSpec::Type::character) {
            if (!append_chr(tmp_, val->num())) {
                return false;
            }
            align(buf_, tmp_.view(), spec);
            return true;
        }

        append_num(tmp_, val->num(), spec);
        size_t start = val->num() < 0 || spec.sign != FormatSpec::Sign::minus ? 1 : 0;

        if (spec.grouping == FormatSpec::Grouping::comma) {
            insert_sep(tmp_, start, ',', spec.type);
        } else if (spec.grouping == FormatSpec::Grouping::underscore) {
            insert_sep(tmp_, start, '_', spec.type);
        } else if (spec.type == FormatSpec::Type::locale) {
            thread_local auto loc = std::locale{""};
            auto sep = std::use_facet<std::numpunct<char>>(loc).thousands_sep();
            insert_sep(tmp_, start, sep, spec.type);
        }

        if (spec.alternate_form) {
            switch (spec.type) {
                case FormatSpec::Type::binary: {
                    insert_prefix(tmp_, start, "0b");
                    break;
                }
                case FormatSpec::Type::octal: {
                    insert_prefix(tmp_, start, "0o");
                    break;
                }
                case FormatSpec::Type::hex_lower: {
                    insert_prefix(tmp_, start, "0x");
                    break;
                }
                case FormatSpec::Type::hex_upper: {
                    insert_prefix(tmp_, start, "0X");
                    break;
                }
                default: {
                    break;
                }
            }
        }

        if (spec.align == FormatSpec::Align::number || (spec.align == FormatSpec::Align::none && spec.zero)) {
            auto padding = static_cast<ptrdiff_t>(tmp_.size() < spec.width ? spec.width - tmp_.size() : 0);
            auto digits = tmp_.size() - start;
            tmp_.extend(padding);
            auto span = tmp_.span();
            std::ranges::copy_backward(span.subspan(start, digits), span.end());
            std::ranges::fill(span.subspan(start, padding), fill_char(spec));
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

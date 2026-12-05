#pragma once

#include <algorithm>
#include <clingo/input/statement.hh>

#include <clingo/core/backend.hh>
#include <clingo/core/logger.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/string.hh>

#include "lexer_state.hh"

#include <deque>
#include <numeric>

namespace CppClingo::Input::Parse {

//! The available tokens produced by the lexer.
enum class TokenType : uint8_t {
    amp,
    anon,
    at,
    bar,
    begin,
    bslash,
    caret,
    colon,
    comma,
    const_,
    count,
    ddot,
    defined,
    dot,
    dstar,
    edge,
    end,
    eq,
    eqeq,
    error,
    error_bc,
    error_escape,
    external,
    false_,
    ge,
    gt,
    heuristic,
    id,
    if_,
    include,
    inf,
    lbrace,
    lbrack,
    le,
    lpar,
    lt,
    max,
    maximize,
    min,
    minimize,
    minus,
    ne,
    not_,
    num,
    parts,
    plus,
    program,
    project,
    qmark,
    rbrace,
    rbrack,
    rpar,
    script,
    script_content,
    script_end,
    sem,
    show,
    slash,
    sort,
    star,
    str,
    str_include,
    sum,
    sump,
    sup,
    theory,
    theory_op,
    tilde,
    true_,
    var,
    wif,
    aspif,
    fstring_start,
    fstring_spec,
    fstring_cont,
    fstring_close,
};

enum class AspifToken : uint8_t {
    space,
    newline,
    end,
    error,
    str,
    num_pos,
    num_neg,
    incremental,
    symbols,
};

#include "parse/lexer_impl_h.hh"

//! The list of lexer conditions for stateful lexing.
enum class Condition : uint8_t {
    program = yycprogram,
    normal = yycnormal,
    theory = yyctheory,
    script = yycscript,
    include = yycinclude,
    fstring = yycfstring,
    fstring_spec = yycfstring_spec,
};

//! Output token in human readable form.
inline auto operator<<(std::ostream &out, TokenType token) -> std::ostream & {
    switch (token) {
        case TokenType::amp: {
            return out << "'&'";
        }
        case TokenType::at: {
            return out << "'@'";
        }
        case TokenType::anon: {
            return out << "'_'";
        }
        case TokenType::bar: {
            return out << "'|'";
        }
        case TokenType::bslash: {
            return out << "'\\'";
        }
        case TokenType::caret: {
            return out << "'^'";
        }
        case TokenType::colon: {
            return out << "':'";
        }
        case TokenType::comma: {
            return out << "','";
        }
        case TokenType::const_: {
            return out << "#const";
        }
        case TokenType::count: {
            return out << "#count";
        }
        case TokenType::defined: {
            return out << "#defined";
        }
        case TokenType::dot: {
            return out << "'.'";
        }
        case TokenType::ddot: {
            return out << "'..'";
        }
        case TokenType::dstar: {
            return out << "'**'";
        }
        case TokenType::edge: {
            return out << "#edge";
        }
        case TokenType::begin: {
            return out << "<bof>";
        }
        case TokenType::end: {
            return out << "<eof>";
        }
        case TokenType::error: {
            return out << "<error>";
        }
        case TokenType::error_bc: {
            return out << "<unclosed-block-comment>";
        }
        case TokenType::error_escape: {
            return out << "<invalid-unicode-escape>";
        }
        case TokenType::external: {
            return out << "#external";
        }
        case TokenType::false_: {
            return out << "#false";
        }
        case TokenType::heuristic: {
            return out << "#heuristic";
        }
        case TokenType::id: {
            return out << "<identifier>";
        }
        case TokenType::include: {
            return out << "#include";
        }
        case TokenType::lpar: {
            return out << "'('";
        }
        case TokenType::lbrack: {
            return out << "'['";
        }
        case TokenType::lbrace: {
            return out << "'{'";
        }
        case TokenType::maximize: {
            return out << "#maximize";
        }
        case TokenType::minimize: {
            return out << "#minimize";
        }
        case TokenType::minus: {
            return out << "'-'";
        }
        case TokenType::not_: {
            return out << "not";
        }
        case TokenType::num: {
            return out << "<number>";
        }
        case TokenType::parts: {
            return out << "#parts";
        }
        case TokenType::plus: {
            return out << "'+'";
        }
        case TokenType::program: {
            return out << "#program";
        }
        case TokenType::project: {
            return out << "#project";
        }
        case TokenType::qmark: {
            return out << "'?'";
        }
        case TokenType::rpar: {
            return out << "')'";
        }
        case TokenType::rbrack: {
            return out << "']'";
        }
        case TokenType::rbrace: {
            return out << "'}'";
        }
        case TokenType::if_: {
            return out << "':-'";
        }
        case TokenType::script: {
            return out << "#script";
        }
        case TokenType::script_content: {
            return out << "<content>";
        }
        case TokenType::script_end: {
            return out << "#end";
        }
        case TokenType::sem: {
            return out << "';'";
        }
        case TokenType::show: {
            return out << "#show";
        }
        case TokenType::sort: {
            return out << "#sort";
        }
        case TokenType::slash: {
            return out << "'/'";
        }
        case TokenType::star: {
            return out << "'*'";
        }
        case TokenType::str: {
            return out << "<string>";
        }
        case TokenType::str_include: {
            return out << "<include-string>";
        }
        case TokenType::sum: {
            return out << "#sum";
        }
        case TokenType::sump: {
            return out << "#sum+";
        }
        case TokenType::sup: {
            return out << "#sup";
        }
        case TokenType::true_: {
            return out << "#true";
        }
        case TokenType::inf: {
            return out << "#inf";
        }
        case TokenType::theory: {
            return out << "#theory";
        }
        case TokenType::theory_op: {
            return out << "<theory-operator>";
        }
        case TokenType::tilde: {
            return out << "'~'";
        }
        case TokenType::var: {
            return out << "<variable>";
        }
        case TokenType::lt: {
            return out << "'<'";
        }
        case TokenType::le: {
            return out << "'<='";
        }
        case TokenType::max: {
            return out << "#max";
        }
        case TokenType::min: {
            return out << "#min";
        }
        case TokenType::gt: {
            return out << "'>'";
        }
        case TokenType::ge: {
            return out << "'>='";
        }
        case TokenType::eq: {
            return out << "'='";
        }
        case TokenType::eqeq: {
            return out << "'=='";
        }
        case TokenType::ne: {
            return out << "'!='";
        }
        case TokenType::wif: {
            return out << "':~'";
        }
        case TokenType::aspif: {
            return out << "asp";
        }
        case TokenType::fstring_start: {
            return out << "f\"";
        }
        case TokenType::fstring_spec: {
            return out << "<f-string-spec>";
        }
        case TokenType::fstring_cont: {
            return out << "<f-string-literal>";
        }
        case TokenType::fstring_close: {
            return out << "<f-string-close>";
        }
    }
    return out;
}

//! The available productions.
enum class Prod : uint8_t {
    ty_term,
    ty_fun,
    ty_seq,
    term,
    fun,
    add,
    sub,
    mul,
    exp,
    uminus,
    bneg,
    div,
    mod,
    band,
    bor,
    bxor,
    interval,
    tup,
    abs,
    fstr,
    fstr_field,
};

//! Capture a position in a file.
using Pos = std::pair<size_t, size_t>;

//! Capture a partial absolute term.
struct Abs {
    Abs(size_t line, size_t column) : line{line}, column{column} {}
    std::vector<Term> args;
    size_t line;
    size_t column;
};

//! Capture a partial function term.
struct Fun {
    Fun(size_t line, size_t column, String name, bool external, std::vector<ArgumentTuple> args,
        std::vector<Argument> tup)
        : args{std::move(args)}, tup{std::move(tup)}, line{line}, column{column}, name{name}, external{external} {}
    void finish_pool() {
        args.emplace_back(ArgumentArray(std::make_move_iterator(tup.begin()), std::make_move_iterator(tup.end())));
        tup.clear();
    }
    std::vector<ArgumentTuple> args;
    std::vector<Argument> tup;
    size_t line;
    size_t column;
    String name;
    bool external;
};

//! Capture a partial tuple term.
struct Tup {
    Tup(size_t line, size_t column, std::vector<TupleElement> args, std::vector<Argument> tup)
        : args{std::move(args)}, tup{std::move(tup)}, line{line}, column{column} {}

    void finish_pool() {
        if (term && tup.size() == 1) {
            args.emplace_back(std::move(std::get<Term>(tup.front())));
        } else {
            args.emplace_back(
                ArgumentTuple{ArgumentArray(std::make_move_iterator(tup.begin()), std::make_move_iterator(tup.end()))});
        }
        term = true;
        tup.clear();
    }

    std::vector<TupleElement> args;
    std::vector<Argument> tup;
    size_t line;
    size_t column;
    bool term = true;
};

struct TyTerm {
    TyTerm(size_t line, size_t column) : line{line}, column{column} {}
    size_t line;
    size_t column;
    std::vector<UnparsedElement> elems;
};

struct TyFun {
    TyFun(size_t line, size_t column, String name, StringVec ops)
        : line{line}, column{column}, ops{std::move(ops)}, name{name} {}
    size_t line;
    size_t column;
    StringVec ops;
    String name;
    std::vector<TheoryTerm> args;
};

struct TySeq {
    TySeq(size_t line, size_t column, StringVec ops, TheoryTermTupleType type)
        : line{line}, column{column}, ops{std::move(ops)}, type{type}, tuple{type != TheoryTermTupleType::tuple} {}
    size_t line;
    size_t column;
    StringVec ops;
    std::vector<TheoryTerm> args;
    TheoryTermTupleType type;
    bool tuple;
};

//! Capture a partial function term.
struct SymFun {
    explicit SymFun(String name) : name{name} {}
    std::vector<Symbol> args;
    String name;
};

//! Capture a partial tuple term.
struct SymTup {
    SymTup() = default;

    std::vector<Symbol> tup;
    bool term = true;
};

struct FStr {
    FStr(size_t line, size_t column) : line{line}, column{column} {}
    std::vector<FormatField> fields;
    size_t line;
    size_t column;
};

//! The parser implementation.
//! A pool of scratch vectors to collect elements before constructing arrays.
//!
//! Vectors given back keep their capacity, so that reusing them avoids
//! allocations.
template <class T> class ScratchPool {
  public:
    //! Take an empty vector.
    auto take() -> std::vector<T> {
        if (free_.empty()) {
            return {};
        }
        auto res = std::move(free_.back());
        free_.pop_back();
        return res;
    }
    //! Give back a vector.
    void give(std::vector<T> &&vec) {
        vec.clear();
        free_.emplace_back(std::move(vec));
    }

  private:
    std::vector<std::vector<T>> free_;
};

class ParserState {
  public:
    //! Contstructor.
    //!
    //! The optional backends should be given for aspif parsing.
    ParserState(Logger &log, SymbolStore &store, ProgramBackend *prg_backend = nullptr,
                TheoryBackend *thy_backend = nullptr)
        : log_{&log}, store_{&store}, prg_backend_{prg_backend}, thy_backend_{thy_backend} {}

    //! Initialize the parser state with the given string.
    void init(std::string_view in, String file) {
        mark_ = 0;
        stms_.clear();
        token_ = TokenType::begin;
        prev_ = TokenType::begin;
        file_ = store_->static_string(file.view());
        cond_ = prg_backend_ != nullptr && thy_backend_ != nullptr ? yycprogram : yycnormal;
        state_.init(in, YYMAXFILL);
    }

    //! Initialize the parser state with the given stream.
    void init(std::istream &in, String file) {
        mark_ = 0;
        stms_.clear();
        token_ = TokenType::begin;
        prev_ = TokenType::begin;
        file_ = store_->static_string(file.view());
        cond_ = prg_backend_ != nullptr && thy_backend_ != nullptr ? yycprogram : yycnormal;
        state_.init(in, YYMAXFILL);
    }

    //! Get the associated symbol store.
    [[nodiscard]] auto store() const -> SymbolStore & { return *store_; }

    //! Get the associated logger.
    [[nodiscard]] auto log() const -> Logger & { return *log_; }

    //! Get the string representation of the current token.
    auto view() -> std::string_view { return state_.view(); }

    //! Get the string representation of a token.
    //!
    //! The function removes quotes from str tokens.
    auto str() -> String {
        if (token() == TokenType::str || token() == TokenType::str_include) {
            auto view = this->view().substr(1);
            view.remove_suffix(1);
            // strings without escapes need no unquoting
            if (view.find('\\') == std::string_view::npos) {
                return store().string_ref(view);
            }
            auto &buf = this->buf(view.size());
            Util::unquote(view, std::back_inserter(buf));
            return store().string_ref(std::string_view{buf.begin(), buf.end()});
        }
        return store().string_ref(view());
    }

    //! Get the numeric representation of a num token.
    auto num() -> Number {
        assert(token() == TokenType::num);
        auto view = this->view();
        auto base = Base::dec;
        if (view.starts_with("0b")) {
            base = Base::bin;
        } else if (view.starts_with("0o")) {
            base = Base::oct;
        } else if (view.starts_with("0x")) {
            base = Base::hex;
        }
        if (base != Base::dec) {
            view = view.substr(2);
        }
        // numbers without digit separators can be converted directly
        if (view.find('\'') == std::string_view::npos) {
            return Number{view, base};
        }
        auto &buf = this->buf(view.size());
        std::ranges::copy_if(view, std::back_inserter(buf), [](char c) { return c != '\''; });
        return Number{buf.c_str(), base};
    }

    //! Get a temporary buffer.
    auto buf(size_t n) -> std::string & {
        buf_.reserve(n);
        buf_.clear();
        return buf_;
    }

    //! Get a string identifying the current input.
    auto file() -> StaticString { return file_; }

    //! Get the starting line of the current token.
    auto token_line() -> size_t { return state_.token_line(); }

    //! Get the starting column of the current token.
    auto token_column() -> size_t { return state_.token_column(); }

    //! Get the ending line of the current token.
    auto cursor_line() -> size_t { return state_.cursor_line(); }

    //! Get the ending column of the current token.
    auto cursor_column() -> size_t { return state_.cursor_column(); }

    auto token_pos() -> Position { return Position{file_, state_.token_line(), state_.token_column()}; }

    auto cursor_pos() -> Position { return Position{file_, state_.cursor_line(), state_.cursor_column()}; }

    //! Compute the location of the current token.
    auto loc() -> Location { return Location{token_pos(), cursor_pos()}; }

    //! Get the current token.
    auto token() -> TokenType { return token_; }

    //! Mark number of current statements.
    void mark_stms() { mark_ = stms_.size(); }

    //! Check if there are stored statements.
    [[nodiscard]] auto has_stms() const -> bool { return mark_ > 0; }

    //! Pop a stored statement.
    auto pop_stm() -> std::optional<Stm> {
        if (mark_ > 0) {
            --mark_;
            auto res = std::move(stms_.front());
            stms_.pop_front();
            return res;
        }
        return std::nullopt;
    }

    //! Add a comment.
    void push_comment(bool bc = false) {
        auto x = view();
        stms_.emplace_back(StmComment{loc(), bc ? CommentType::block : CommentType::line, store().string_ref(x)});
        state_.start();
    }

    //! Add a statement.
    void push_stm(Stm stm) {
        // Note: insertion is avoidable (but should also not be harmful here)
        stms_.insert(std::next(stms_.begin(), static_cast<std::ptrdiff_t>(mark_)), std::move(stm));
        ++mark_;
    }

    //! Initialize the state to parse a production.
    void init(Prod prod) {
        stack_.clear();
        values_.clear();
        push(prod);
    }

    //! Check if the production stack is empty.
    auto empty() -> bool { return stack_.empty(); }

    //! Pop the last production.
    auto pop() -> Prod {
        assert(!stack_.empty());
        auto ret = stack_.back();
        stack_.pop_back();
        return ret;
    }

    //! Get the last production.
    auto top() -> Prod { return stack_.back(); }

    //! Replace the last production.
    void replace(Prod prod) {
        assert(!stack_.empty());
        stack_.back() = prod;
    }

    //! Push the given production on the production stack.
    void push(Prod prod) { stack_.emplace_back(prod); }

    //! Check if the value stack is empty.
    auto empty_value() -> bool { return values_.empty(); }

    //! Pop the last element on the value stack.
    template <class T> auto pop_value() -> T {
        auto res = std::move(top_value<T>());
        values_.pop_back();
        return res;
    }

    //! Get a reference to the last element on the value stack.
    template <class T> auto top_value() -> T & {
        assert(!values_.empty() && std::holds_alternative<T>(values_.back()));
        return std::get<T>(values_.back());
    }

    //! Get a reference to the i-th last element on the value stack.
    template <class T> auto top_value(size_t i) -> T & {
        assert(i < values_.size());
        auto j = values_.size() - 1 - i;
        assert(std::holds_alternative<T>(values_[j]));
        return std::get<T>(values_[j]);
    }

    //! Whether to fold function and tuple terms into symbols.
    //!
    //! Folding has to be disabled when parsing terms that might be signatures
    //! because it makes terms like `a()` or `(a)` indistinguishable from `a`.
    auto fold() -> bool & { return fold_; }

    //! The location of the last parsed term enclosed in parentheses.
    //!
    //! Used to reject parenthesized atoms like `(a)`, which folding would
    //! otherwise turn into plain atoms.
    auto paren() -> std::optional<Location> & { return paren_; }

    //! Scratch vectors for function arguments.
    auto scratch_args() -> ScratchPool<Argument> & { return scratch_args_; }

    //! Scratch vectors for argument pools.
    auto scratch_pools() -> ScratchPool<ArgumentTuple> & { return scratch_pools_; }

    //! Scratch vectors for symbols.
    auto scratch_syms() -> ScratchPool<Symbol> & { return scratch_syms_; }

    //! Scratch vectors for tuple elements.
    auto scratch_elems() -> ScratchPool<TupleElement> & { return scratch_elems_; }

    //! Push an element on the value stack.
    template <class T, class... U> void push_value(U &&...args) {
        values_.emplace_back(std::in_place_type<T>, std::forward<U>(args)...);
    }

    //! Replace the last element on the value stack.
    template <class T, class... U> void replace_value(U &&...args) {
        assert(!values_.empty());
        values_.back().emplace<T>(std::forward<U>(args)...);
    }

    //! Report an error message indicating that one of the given tokens was expected.
    //!
    //! Lexer errors are reported without the list of expected tokens because
    //! the invalid token itself is the problem.
    template <auto ret = false> auto expected(auto... expected) {
        if (log_->check(MessageCode::error)) {
            auto rep = Report{*log_, MessageCode::error, loc()};
            if (!report_lexer_error_(rep.out())) {
                rep.out() << "expected one of";
                ((rep.out() << " " << expected), ...);
                rep.out() << " but got " << token_;
            }
        }
        return ret;
    }

    //! Check if the current token is among the given ones.
    auto expect(auto... expected) {
        CLINGO_IGNORE_PAR_EQ_B
        if (((token_ == expected) || ...)) {
            return true;
        }
        CLINGO_IGNORE_PAR_EQ_E
        return this->expected(expected...);
    }

    //! Compute the next token discarding the last one.
    void consume() {
        trailer_ = trailer_ || (token_ == TokenType::lbrack && prev_ == TokenType::dot);
        prev_ = token_;
        token_cond_ = cond_;
        token_ = lex_();
    }

    //! Whether the current statement opened a tuple after its dot like in
    //! `:~ a. [1]`.
    //!
    //! Used during error recovery and reset when parsing a statement.
    auto trailer() -> bool & { return trailer_; }

    //! Revert the last consume call.
    //!
    //! Note that this leaves the token as is and can only be used once after a
    //! call to consume.
    void unconsume() { state_.unconsume(); }

    //! Compute the next aspif token (excluding strings).
    //!
    //! Requires the parser to be in aspif mode.
    auto lex_aspif() -> AspifToken;

    //! Try to lex a newline-terminated string.
    //!
    //! Requires the parser to be in aspif mode.
    auto lex_str() -> AspifToken;

    //! Try to lex a string with the give size.
    //!
    //! Requires the parser to be in aspif mode.
    auto lex_str(size_t n) -> AspifToken;

    //! Get the associated program backend.
    auto prg_backend() -> ProgramBackend * { return prg_backend_; }

    //! Get the associated theory backend.
    auto thy_backend() -> TheoryBackend * { return thy_backend_; }

    //! Compute the next token discarding the last one.
    void consume(Condition cond) {
        auto old = cond_;
        condition(cond);
        consume();
        cond_ = old;
    }

    //! Check if the given token matches the current one.
    //!
    //! In case of a match, it consumes the token.
    auto branch(TokenType token) -> bool {
        if (token_ == token) {
            consume();
            return true;
        }
        return false;
    }

    //! Consume the current token if it matches the given one.
    //!
    //! Reports an error and returns false otherwise.
    auto skip(TokenType token) -> bool {
        if (!expect(token)) {
            return false;
        }
        consume();
        return true;
    }

    //! Consume the last token of a statement extending the given location to its end.
    //!
    //! Comments lexed while looking ahead are reported after the statement.
    void finish_stm(Location &loc) {
        loc += cursor_pos();
        mark_stms();
        consume();
    }

    //! Like finish_stm() but first checks that the current token matches the given one.
    auto finish_stm(Location &loc, TokenType token) -> bool {
        if (!expect(token)) {
            return false;
        }
        finish_stm(loc);
        return true;
    }

    //! Set the lexer condition.
    void condition(Condition cond) { cond_ = static_cast<int>(cond); }

    //! Parse as long as the current token matches one of the given ones.
    template <class P, class... C>
    auto while_token(P parse, C... cond)
        -> std::optional<std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>> {
        auto elems = std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>{};
        while (((token() == cond) || ...)) {
            if (auto elem = std::invoke(parse, *this); elem) {
                elems.emplace_back(*std::move(elem));
            } else {
                return std::nullopt;
            }
        }
        return elems;
    }

    //! Repeatedly consume token and parse until a stop token is reached.
    //!
    //! The stop token is not consumed. Allows for parsing empty lists.
    template <class P, class... S>
    auto repeat_until(TokenType sep, P parse, S... stop)
        -> std::optional<std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>> {
        auto elems = std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>{};
        if (((token() != stop) && ...)) {
            while (token() == sep) {
                consume();
                if (auto elem = std::invoke(parse, *this); elem) {
                    elems.emplace_back(*std::move(elem));
                } else {
                    return std::nullopt;
                }
                if (((token() == stop) || ...)) {
                    break;
                }
            }
        }
        return elems;
    }

    //! Parse a separated list until a stop token is reached.
    //!
    //! The stop token is not consumed. Allows for parsing empty lists.
    template <class P, class... S>
    auto separated_until(P parse, TokenType sep, S... stop)
        -> std::optional<std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>> {
        if (((token() == stop) || ...)) {
            return std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>{};
        }
        return separated(std::move(parse), sep, stop...);
    }

    //! Parse a non-empty separated list until a stop token is reached.
    //!
    //! The stop token is not consumed.
    template <class P, class... S>
    auto separated(P parse, TokenType sep, S... stop)
        -> std::optional<std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>> {
        auto elems = std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>{};
        while (true) {
            auto elem = std::invoke(parse, *this);
            if (!elem) {
                return std::nullopt;
            }
            elems.emplace_back(*std::move(elem));
            if (((token() == stop) || ...)) {
                return elems;
            }
            if (token() != sep) {
                return expected<std::nullopt>(sep, stop...);
            }
            consume();
        }
    }

    //! Parse a delimited list.
    //!
    //! Note that this does not consume the closing delimiter providing a
    //! convenient way to obtain the end of the list.
    template <class P>
    auto delimited(TokenType open, P parse, TokenType sep, TokenType close)
        -> std::optional<std::vector<typename std::invoke_result_t<P, ParserState &>::value_type>> {
        if (token() != open) {
            return expected<std::nullopt>(open);
        }
        consume();
        return separated_until(std::move(parse), sep, close);
    }

  private:
    using Value = std::variant<Pos, Term, Abs, Fun, Tup, TyTerm, TyFun, TySeq, FStr, Symbol, SymFun, SymTup>;

    //! Compute the next token.
    auto lex_() -> TokenType;

    //! Describe the current token if it is a lexer error.
    //!
    //! Returns false if the current token is not an error.
    auto report_lexer_error_(std::ostream &out) -> bool {
        switch (token_) {
            case TokenType::error_bc: {
                out << "unterminated block comment";
                return true;
            }
            case TokenType::error_escape: {
                out << "invalid unicode escape in string";
                return true;
            }
            case TokenType::error: {
                auto view = state_.view();
                if (token_cond_ == yycfstring) {
                    out << "invalid format string";
                } else if (token_cond_ == yycfstring_spec) {
                    out << "invalid format specification";
                } else if (view.starts_with('#')) {
                    out << "unknown directive `" << view << "`";
                } else if (view == "\"") {
                    out << "unterminated string or invalid escape sequence";
                } else if (view.empty() || view.front() == '\0') {
                    out << "unexpected null byte";
                } else {
                    out << "unexpected `" << view << "`";
                }
                return true;
            }
            default: {
                return false;
            }
        }
    }

    //! Check that the unicode escapes of the current string token denote
    //! valid code points.
    //!
    //! Returns the given token if this is the case and an error token
    //! otherwise. The lexer already ensures that escapes are well-formed and
    //! have at most six hex digits.
    auto check_escapes_(TokenType token) -> TokenType {
        for (auto view = state_.view();;) {
            // drop everything up to and including the next escaped character
            view.remove_prefix(std::min(view.find('\\'), view.size()));
            if (view.size() < 2) {
                return token;
            }
            auto escaped = view[1];
            view.remove_prefix(2);
            if (escaped != 'u') {
                continue;
            }
            // the remaining view starts with {hex...}
            auto hex = view.substr(1, view.find('}') - 1);
            view.remove_prefix(hex.size() + 2);
            auto cp = std::accumulate(hex.begin(), hex.end(), uint32_t{0},
                                      [](uint32_t cp, char c) { return (cp << 4U) | Util::Detail::hex_val(c); });
            if (!Util::valid_code_point(cp)) {
                return TokenType::error_escape;
            }
        }
    }

    LexerState state_;
    Logger *log_;
    SymbolStore *store_;
    ProgramBackend *prg_backend_ = nullptr;
    TheoryBackend *thy_backend_ = nullptr;
    StaticString file_;
    std::vector<Prod> stack_;
    std::vector<Value> values_;
    ScratchPool<Argument> scratch_args_;
    bool fold_ = true;
    std::optional<Location> paren_;
    TokenType prev_ = TokenType::begin;
    bool trailer_ = false;
    ScratchPool<ArgumentTuple> scratch_pools_;
    ScratchPool<Symbol> scratch_syms_;
    ScratchPool<TupleElement> scratch_elems_;
    std::deque<Stm> stms_;
    std::string buf_;
    size_t mark_ = 0;
    int cond_ = yycnormal;
    //! The lexer condition the current token was lexed in.
    int token_cond_ = yycnormal;
    int bc_cond_ = 0;
    int bc_ = 0;
    TokenType token_ = TokenType::begin;
};

//! RAII helper to set and restore a condition.
struct set_condition {
    set_condition(ParserState &state, Condition init, Condition restore) : state{&state}, restore{restore} {
        state.condition(init);
    }
    ~set_condition() { state->condition(restore); }
    ParserState *state;
    Condition restore;
};

//! Parse a sign.
auto parse_sign(ParserState &state) -> Sign;

//! Check if a term can start with the given token.
auto check_term(TokenType token) -> bool;

//! Parse a term.
//!
//! Uses a hand written bottom up parser with a stack to avoid stack
//! overflows.
auto parse_term(ParserState &state) -> std::optional<Term>;

//! Parse a symbol.
auto parse_symbol(ParserState &state) -> std::optional<SharedSymbol>;

//! Parse the program params to ground.
auto parse_program_parts(ParserState &state, TokenType end) -> std::optional<ProgramParamVec>;

//! Parse a constant definition.
auto parse_const_def(ParserState &state) -> std::optional<std::pair<SharedString, SharedSymbol>>;

//! Parse a theory term.
//!
//! Uses a hand written bottom up parser with a stack to avoid stack overflows.
//! Furthermore, the function assumes that the lexer is in theory mode.
auto parse_theory_term(ParserState &state) -> std::optional<TheoryTerm>;

//! Parse the name, elements, and guard of a theory atom.
//!
//! Assumes that the current token is '&'.
auto parse_theory_atom(ParserState &state)
    -> std::optional<std::tuple<Term, TheoryElementArray, std::optional<TheoryRGuard>, Position>>;

//! Check if the token is a relation.
auto check_relation(TokenType token) -> std::optional<Relation>;

//! Parse atom arguments enclode in parentheses.
//!
//! Does not consume the closing parenthesis
auto parse_args(ParserState &state) -> std::optional<PoolArray>;

//! Continue parsing a comparison literal.
auto cont_literal(ParserState &state, Position pos, Sign sign, Term term, Relation rel) -> std::optional<Lit>;

//! Continue parsing a symbolic or comparison literal.
auto cont_literal(ParserState &state, Position pos, Sign sign, Term term) -> std::optional<Lit>;

//! Continue parsing a literal.
auto cont_literal(ParserState &state, Position pos, Sign sign) -> std::optional<Lit>;

//! Parse a literal.
auto parse_literal(ParserState &state) -> std::optional<Lit>;

//! Parse a set aggregate element.
auto parse_set_aggr_elem(ParserState &state) -> std::optional<SetAggregateElement>;

//! Parse an optional rhs guard.
auto parse_rguard(ParserState &state) -> std::optional<RGuard>;

//! Check if the token represents an aggregate function.
auto check_aggregate(TokenType token) -> std::optional<AggregateFunction>;

//! Parse a body literal.
auto parse_body_literal(ParserState &state) -> std::optional<BdLit>;

//! Parse a head literal.
auto parse_head_literal(ParserState &state) -> std::optional<HdLit>;

//! Parse a statement.
auto parse_statement(ParserState &state) -> std::optional<Stm>;

//! Parse aspif.
auto parse_aspif(ParserState &state) -> bool;

//! Scan next statement.
auto scan_statement(ParserState &state) -> std::pair<std::optional<Stm>, bool>;

} // namespace CppClingo::Input::Parse

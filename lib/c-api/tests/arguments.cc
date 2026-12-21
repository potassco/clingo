#include <clingo/ast.h>
#include <clingo/backend.h>
#include <clingo/base.h>
#include <clingo/config.h>
#include <clingo/control.h>
#include <clingo/core.h>
#include <clingo/ground.h>
#include <clingo/model.h>
#include <clingo/observe.h>
#include <clingo/propagate.h>
#include <clingo/script.h>
#include <clingo/solve.h>
#include <clingo/stats.h>
#include <clingo/symbol.h>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Clingo::Test {

namespace {

//! Get the code of the current error.
auto error_code() -> clingo_result_t {
    auto code = clingo_result_t{clingo_result_success};
    clingo_get_error(&code, nullptr);
    return code;
}

//! Get the message of the current error.
auto error_message() -> std::string_view {
    auto msg = clingo_string_t{nullptr, 0};
    clingo_get_error(nullptr, &msg);
    return {msg.data, msg.size};
}

//! Check that the last call failed with invalid arguments of the given function.
auto failed_invalid(bool res, std::string_view name) -> bool {
    auto ok = !res && error_code() == clingo_result_invalid &&
              error_message() == std::string{"invalid arguments: "}.append(name);
    clingo_clear_error();
    return ok;
}

//! Check that the last call failed with an index out of range of the given function.
auto failed_range(bool res, std::string_view name) -> bool {
    auto ok = !res && error_code() == clingo_result_range &&
              error_message() == std::string{"index out of range: "}.append(name);
    clingo_clear_error();
    return ok;
}

//! Logger counting how often its data was freed.
struct Logger {
    static void log([[maybe_unused]] clingo_message_t const *message, [[maybe_unused]] void *data) {}
    static void free(void *data) { ++*static_cast<int *>(data); }
};

} // namespace

TEST_CASE("c-api-logger") {
    using Messages = std::vector<std::pair<clingo_message_code_t, std::string>>;
    auto output = [](clingo_message_t const *message, void *data) {
        auto text = std::string{message->text, message->size};
        for (auto const &note : std::span{message->notes, message->notes_size}) {
            REQUIRE(note.location == nullptr);
            text.append(" [").append(note.text, note.size).append("]");
        }
        static_cast<Messages *>(data)->emplace_back(message->code, std::move(text));
        REQUIRE(message->location == nullptr);
    };
    auto message = [](clingo_message_code_t code, char const *text) {
        return clingo_message_t{code, text, std::strlen(text), nullptr, nullptr, 0};
    };
    auto msgs = Messages{};
    clingo_logger_t *logger = nullptr;
    REQUIRE(failed_invalid(clingo_logger_new(output, nullptr, &msgs, 1, nullptr), "clingo_logger_new"));
    {
        // the logger owns its data, also on failure
        auto freed = 0;
        REQUIRE(failed_invalid(clingo_logger_new(Logger::log, Logger::free, &freed, 0, nullptr), "clingo_logger_new"));
        REQUIRE(freed == 1);
    }
    REQUIRE(clingo_logger_new(output, nullptr, &msgs, 1, &logger));
    REQUIRE(clingo_logger_get_limit(logger) == 1);
    // the limit counts info messages and warnings but not errors
    auto msg_a = message(clingo_message_code_warn, "a");
    clingo_logger_log(logger, &msg_a);
    auto msg_b = message(clingo_message_code_warn, "b");
    clingo_logger_log(logger, &msg_b);
    auto msg_c = message(clingo_message_code_error, "c");
    clingo_logger_log(logger, &msg_c);
    REQUIRE(!clingo_logger_check(logger, clingo_message_code_info));
    auto notes = std::array{clingo_note_t{"x", 1, nullptr}, clingo_note_t{"y", 1, nullptr}};
    auto msg_d = clingo_message_t{clingo_message_code_info, "d", 1, nullptr, notes.data(), notes.size()};
    clingo_logger_print(logger, &msg_d);
    // unknown codes are treated as errors
    static constexpr auto unknown = clingo_message_code_t{42};
    auto msg_e = message(unknown, "e");
    clingo_logger_log(logger, &msg_e);
    REQUIRE(clingo_logger_enabled(logger, -1));
    REQUIRE(msgs == Messages{{clingo_message_code_warn, "a"},
                             {clingo_message_code_error, "c"},
                             {clingo_message_code_info, "d [x] [y]"},
                             {clingo_message_code_error, "e"}});
    clingo_logger_set_limit(logger, 0);
    REQUIRE(clingo_logger_check(logger, clingo_message_code_info));
    REQUIRE(!clingo_logger_enabled(logger, clingo_message_code_debug));
    clingo_logger_enable(logger, clingo_message_code_atom_undefined, false);
    REQUIRE(!clingo_logger_enabled(logger, clingo_message_code_atom_undefined));
    REQUIRE(!clingo_logger_check(logger, clingo_message_code_atom_undefined));
    clingo_logger_enable(logger, clingo_message_code_error, false);
    REQUIRE(clingo_logger_enabled(logger, clingo_message_code_error));
    // messages below the log level are dropped
    REQUIRE(clingo_logger_get_level(logger) == clingo_message_code_info);
    clingo_logger_set_level(logger, clingo_message_code_warn);
    REQUIRE(clingo_logger_get_level(logger) == clingo_message_code_warn);
    REQUIRE(!clingo_logger_check(logger, clingo_message_code_global_variable));
    REQUIRE(clingo_logger_check(logger, clingo_message_code_warn));
    clingo_logger_set_level(logger, unknown);
    REQUIRE(clingo_logger_get_level(logger) == clingo_message_code_error);
    REQUIRE(!clingo_logger_check(logger, clingo_message_code_warn));
    REQUIRE(clingo_logger_check(logger, clingo_message_code_error));
    clingo_logger_acquire(nullptr);
    clingo_logger_release(nullptr);
    clingo_logger_release(logger);
}

TEST_CASE("c-api-logger-release") {
    // the output callback may release the last reference to its logger
    struct Data {
        clingo_logger_t *logger = nullptr;
        int calls = 0;
    };
    auto output = [](clingo_message_t const *message, void *data) {
        auto *self = static_cast<Data *>(data);
        ++self->calls;
        REQUIRE(message->code == clingo_message_code_warn);
        clingo_logger_release(std::exchange(self->logger, nullptr));
    };
    auto data = Data{};
    REQUIRE(clingo_logger_new(output, nullptr, &data, 0, &data.logger));
    auto msg = clingo_message_t{clingo_message_code_warn, "x", 1, nullptr, nullptr, 0};
    clingo_logger_print(data.logger, &msg);
    REQUIRE(data.calls == 1);
    REQUIRE(data.logger == nullptr);
}

TEST_CASE("c-api-error") {
    REQUIRE(!clingo_set_error(clingo_result_runtime, "abc", 2));
    REQUIRE(error_code() == clingo_result_runtime);
    REQUIRE(error_message() == "ab");
    REQUIRE(!clingo_set_error(clingo_result_logic, nullptr, 3));
    REQUIRE(error_code() == clingo_result_logic);
    REQUIRE(error_message().empty());
    clingo_get_error(nullptr, nullptr);
    clingo_clear_error();
    REQUIRE(error_code() == clingo_result_success);
}

TEST_CASE("c-api-core") {
    SECTION("version") {
        auto major = 0;
        clingo_version(&major, nullptr, nullptr);
        REQUIRE(major == CLINGO_VERSION_MAJOR);
    }
    SECTION("lib") {
        clingo_lib_t *lib = nullptr;
        REQUIRE(failed_invalid(clingo_lib_new(0, nullptr), "clingo_lib_new"));
        REQUIRE(failed_invalid(clingo_lib_new(8, &lib), "clingo_lib_new"));
        REQUIRE(clingo_lib_new(0, &lib));
        REQUIRE(failed_invalid(clingo_lib_set_owner(lib, nullptr, nullptr), "clingo_lib_set_owner"));
        REQUIRE(failed_invalid(clingo_lib_add_finalizer(lib, nullptr, nullptr), "clingo_lib_add_finalizer"));
        clingo_lib_release(lib);
        clingo_lib_release(nullptr);
        clingo_lib_acquire(nullptr);
    }
    SECTION("serial") {
        clingo_lib_t *lib_a = nullptr;
        clingo_lib_t *lib_b = nullptr;
        REQUIRE(clingo_lib_new(0, &lib_a));
        REQUIRE(clingo_lib_new(0, &lib_b));
        auto serial_a = clingo_lib_get_serial(lib_a);
        auto serial_b = clingo_lib_get_serial(lib_b);
        REQUIRE(serial_a != 0);
        REQUIRE(serial_b != 0);
        REQUIRE(serial_a != serial_b);
        REQUIRE(clingo_lib_get_serial(lib_a) == serial_a);
        clingo_lib_release(lib_b);
        clingo_lib_release(lib_a);
    }
    SECTION("string builder") {
        clingo_string_builder_t *bld = nullptr;
        REQUIRE(failed_invalid(clingo_string_builder_new(nullptr), "clingo_string_builder_new"));
        REQUIRE(clingo_string_builder_new(&bld));
        REQUIRE(clingo_string_builder_append(bld, nullptr, 0));
        REQUIRE(failed_invalid(clingo_string_builder_append(bld, nullptr, 1), "clingo_string_builder_append"));
        REQUIRE(failed_invalid(clingo_string_builder_string(bld, nullptr), "clingo_string_builder_string"));
        REQUIRE(failed_invalid(clingo_string_builder_copy(bld, nullptr), "clingo_string_builder_copy"));
        clingo_string_builder_free(bld);
        clingo_string_builder_free(nullptr);
    }
    SECTION("location") {
        clingo_lib_t *lib = nullptr;
        REQUIRE(clingo_lib_new(0, &lib));
        clingo_position_t const *pos = nullptr;
        REQUIRE(failed_invalid(clingo_position_new(lib, nullptr, 1, 1, 1, &pos), "clingo_position_new"));
        REQUIRE(failed_invalid(clingo_position_new(nullptr, "a", 1, 1, 1, &pos), "clingo_position_new"));
        REQUIRE(clingo_position_new(lib, nullptr, 0, 1, 1, &pos));
        clingo_position_t const *cpy = pos;
        REQUIRE(clingo_position_copy(nullptr, &cpy));
        REQUIRE(cpy == nullptr);
        clingo_location_t const *loc = nullptr;
        REQUIRE(failed_invalid(clingo_location_new(pos, nullptr, &loc), "clingo_location_new"));
        REQUIRE(clingo_location_new(pos, pos, &loc));
        REQUIRE(failed_invalid(clingo_location_to_string(loc, nullptr), "clingo_location_to_string"));
        REQUIRE(failed_invalid(clingo_position_to_string(nullptr, nullptr), "clingo_position_to_string"));
        clingo_location_free(loc);
        clingo_position_free(pos);
        clingo_location_free(nullptr);
        clingo_position_free(nullptr);
        clingo_lib_release(lib);
    }
}

TEST_CASE("c-api-symbol") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    auto sym = clingo_symbol_t{0};
    REQUIRE(failed_invalid(clingo_symbol_create_string(lib, nullptr, 1, &sym), "clingo_symbol_create_string"));
    REQUIRE(failed_invalid(clingo_symbol_create_tuple(lib, nullptr, 1, &sym), "clingo_symbol_create_tuple"));
    REQUIRE(failed_invalid(clingo_symbol_create_function(lib, "f", 1, nullptr, 2, true, &sym),
                           "clingo_symbol_create_function"));
    REQUIRE(failed_invalid(clingo_parse_term(nullptr, "f", 1, nullptr, &sym), "clingo_parse_term"));
    REQUIRE(clingo_parse_term(lib, "f(1,2)", 6, nullptr, &sym));
    auto size = size_t{0};
    REQUIRE(clingo_symbol_arguments(sym, nullptr, &size));
    REQUIRE(size == 2);
    REQUIRE(clingo_symbol_arguments(sym, nullptr, nullptr));
    auto num = int32_t{0};
    REQUIRE(failed_invalid(clingo_symbol_number(sym, &num), "clingo_symbol_number"));
    auto str = clingo_string_t{nullptr, 0};
    REQUIRE(failed_invalid(clingo_symbol_string(sym, &str), "clingo_symbol_string"));
    REQUIRE(failed_invalid(clingo_symbol_name(sym, nullptr), "clingo_symbol_name"));
    REQUIRE(failed_invalid(clingo_symbol_to_string(sym, nullptr), "clingo_symbol_to_string"));
    clingo_symbol_acquire(0);
    clingo_symbol_release(0);
    clingo_symbol_release(sym);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-ast") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_ast_t *ast = nullptr;
    REQUIRE(failed_invalid(clingo_ast_parse_expression(nullptr, clingo_ast_parse_type_term, "a", 1, nullptr, &ast),
                           "clingo_ast_parse_expression"));
    REQUIRE(failed_invalid(clingo_ast_parse_expression(lib, 42, "a", 1, nullptr, &ast), "clingo_ast_parse_expression"));
    REQUIRE(clingo_ast_parse_expression(lib, clingo_ast_parse_type_statement, "a.", 2, nullptr, &ast));
    clingo_ast_t *cpy = ast;
    REQUIRE(clingo_ast_copy(nullptr, &cpy));
    REQUIRE(cpy == nullptr);
    clingo_ast_rewrite_context_t *ctx = nullptr;
    REQUIRE(
        failed_invalid(clingo_ast_rewrite_context_create(nullptr, nullptr, &ctx), "clingo_ast_rewrite_context_create"));
    {
        // the context and the program keep their logger alive
        auto freed = 0;
        clingo_logger_t *logger = nullptr;
        REQUIRE(clingo_logger_new(Logger::log, Logger::free, &freed, 0, &logger));
        REQUIRE(failed_invalid(clingo_ast_rewrite_context_create(nullptr, logger, &ctx),
                               "clingo_ast_rewrite_context_create"));
        REQUIRE(clingo_ast_rewrite_context_create(lib, logger, &ctx));
        clingo_program_t *prg = nullptr;
        REQUIRE(failed_invalid(clingo_program_new(nullptr, logger, &prg), "clingo_program_new"));
        REQUIRE(clingo_program_new(lib, logger, &prg));
        // parse functions borrow the logger
        clingo_symbol_t sym = 0;
        REQUIRE(clingo_parse_term(lib, "f", 1, logger, &sym));
        clingo_logger_release(logger);
        clingo_ast_rewrite_context_free(ctx);
        REQUIRE(freed == 0);
        clingo_program_free(prg);
        REQUIRE(freed == 1);
    }
    REQUIRE(clingo_ast_rewrite_context_create(lib, nullptr, &ctx));
    REQUIRE(
        failed_invalid(clingo_ast_rewrite_context_add_param(nullptr, "a", 1), "clingo_ast_rewrite_context_add_param"));
    REQUIRE(
        failed_invalid(clingo_ast_rewrite_context_add_theory(ctx, nullptr), "clingo_ast_rewrite_context_add_theory"));
    clingo_ast_t **res = nullptr;
    auto size = size_t{0};
    REQUIRE(failed_invalid(clingo_ast_rewrite(nullptr, ast, &res, &size), "clingo_ast_rewrite"));
    REQUIRE(failed_invalid(clingo_ast_rewrite(ctx, ast, nullptr, &size), "clingo_ast_rewrite"));
    REQUIRE(clingo_ast_rewrite(ctx, ast, &res, &size));
    clingo_ast_array_free(res, size);
    clingo_program_t *prg = nullptr;
    REQUIRE(failed_invalid(clingo_program_new(nullptr, nullptr, &prg), "clingo_program_new"));
    REQUIRE(clingo_program_new(lib, nullptr, &prg));
    REQUIRE(failed_invalid(clingo_program_add(prg, nullptr), "clingo_program_add"));
    REQUIRE(clingo_program_add(prg, ast));
    clingo_program_free(prg);
    clingo_program_free(nullptr);
    clingo_ast_rewrite_context_free(ctx);
    clingo_ast_rewrite_context_free(nullptr);
    clingo_ast_free(ast);
    clingo_ast_free(nullptr);
    clingo_ast_array_free(nullptr, 0);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-control") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(failed_invalid(clingo_control_new(lib, nullptr, 1, nullptr, &ctl), "clingo_control_new"));
    auto bad_arg = clingo_string_t{nullptr, 1};
    REQUIRE(failed_invalid(clingo_control_new(lib, &bad_arg, 1, nullptr, &ctl), "clingo_control_new"));
    {
        // the control object keeps its logger alive and exposes it
        auto freed = 0;
        clingo_logger_t *logger = nullptr;
        REQUIRE(clingo_logger_new(Logger::log, Logger::free, &freed, 0, &logger));
        REQUIRE(failed_invalid(clingo_control_new(lib, nullptr, 1, logger, &ctl), "clingo_control_new"));
        REQUIRE(clingo_control_new(lib, nullptr, 0, logger, &ctl));
        REQUIRE(clingo_control_logger(ctl) == logger);
        clingo_logger_release(logger);
        REQUIRE(freed == 0);
        clingo_control_release(ctl);
        REQUIRE(freed == 1);
    }
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    REQUIRE(failed_invalid(clingo_control_parse_string(ctl, nullptr, 1), "clingo_control_parse_string"));
    REQUIRE(failed_invalid(clingo_control_parse_files(ctl, &bad_arg, 1), "clingo_control_parse_files"));
    REQUIRE(clingo_control_parse_string(ctl, "#const x=1.", 11));
    clingo_const_map_t const *map = nullptr;
    REQUIRE(clingo_control_const_map(ctl, &map));
    auto size = size_t{0};
    REQUIRE(clingo_const_map_size(map, &size));
    REQUIRE(size == 1);
    REQUIRE(clingo_const_map_at(map, 0, nullptr, nullptr));
    REQUIRE(failed_range(clingo_const_map_at(map, 1, nullptr, nullptr), "clingo_const_map_at"));
    REQUIRE(clingo_const_map_find(map, "x", 1, nullptr, nullptr));
    REQUIRE(failed_invalid(clingo_control_mode(ctl, nullptr), "clingo_control_mode"));
    REQUIRE(failed_invalid(clingo_control_discard(ctl, 4), "clingo_control_discard"));
    auto part = clingo_part_t{nullptr, 1, nullptr, 0};
    REQUIRE(failed_invalid(clingo_control_set_parts(ctl, &part, 1, true), "clingo_control_set_parts"));
    REQUIRE(clingo_control_get_parts(ctl, nullptr, nullptr, nullptr));
    REQUIRE(failed_invalid(clingo_control_set_buffer(ctl, nullptr, 1), "clingo_control_set_buffer"));
    REQUIRE(clingo_control_set_buffer(ctl, "ab", 2));
    auto buf = clingo_string_t{nullptr, 0};
    REQUIRE(clingo_control_buffer(ctl, &buf));
    REQUIRE(std::string_view{buf.data, buf.size} == "ab");
    REQUIRE(clingo_control_set_buffer(ctl, nullptr, 0));
    REQUIRE(clingo_control_buffer(ctl, &buf));
    REQUIRE(buf.size == 0);
    clingo_control_release(ctl);
    clingo_control_release(nullptr);
    clingo_control_acquire(nullptr);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-ground") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    auto freed = 0;
    auto handler = clingo_ground_event_handler_t{nullptr, nullptr, nullptr, Logger::free};
    auto res = clingo_ground_result_t{};
    // the handler data is freed also if the arguments are invalid
    REQUIRE(
        failed_invalid(clingo_control_ground(nullptr, nullptr, 0, &handler, &freed, &res), "clingo_control_ground"));
    REQUIRE(freed == 1);
    REQUIRE(failed_invalid(clingo_control_ground(ctl, nullptr, 0, &handler, &freed, nullptr), "clingo_control_ground"));
    REQUIRE(freed == 2);
    REQUIRE(failed_invalid(clingo_control_start_ground(ctl, nullptr, 0, &handler, &freed, nullptr),
                           "clingo_control_start_ground"));
    REQUIRE(freed == 3);
    auto part = clingo_part_t{"base", 4, nullptr, 1};
    REQUIRE(failed_invalid(clingo_control_ground(ctl, &part, 1, &handler, &freed, &res), "clingo_control_ground"));
    REQUIRE(freed == 4);
    REQUIRE(failed_invalid(clingo_ground_handle_get(nullptr, nullptr), "clingo_ground_handle_get"));
    REQUIRE(failed_invalid(clingo_ground_handle_cancel(nullptr), "clingo_ground_handle_cancel"));
    clingo_ground_handle_free(nullptr);
    REQUIRE(clingo_control_ground(ctl, nullptr, 0, &handler, &freed, &res));
    REQUIRE(res == clingo_ground_result_ok);
    REQUIRE(freed == 5);
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-solve") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    auto ground_res = clingo_ground_result_t{};
    REQUIRE(clingo_control_ground(ctl, nullptr, 0, nullptr, nullptr, &ground_res));
    auto freed = 0;
    auto handler = clingo_solve_event_handler_t{nullptr, nullptr, nullptr, nullptr, Logger::free};
    clingo_solve_handle_t *hnd = nullptr;
    // the handler data is freed also if the arguments are invalid
    REQUIRE(
        failed_invalid(clingo_control_solve(nullptr, 0, nullptr, 0, &handler, &freed, &hnd), "clingo_control_solve"));
    REQUIRE(freed == 1);
    REQUIRE(failed_invalid(clingo_control_solve(ctl, 8, nullptr, 0, &handler, &freed, &hnd), "clingo_control_solve"));
    REQUIRE(freed == 2);
    REQUIRE(failed_invalid(clingo_control_solve(ctl, 0, nullptr, 1, &handler, &freed, &hnd), "clingo_control_solve"));
    REQUIRE(freed == 3);
    REQUIRE(clingo_control_solve(ctl, clingo_solve_mode_yield, nullptr, 0, &handler, &freed, &hnd));
    auto res = clingo_solve_result_bitset_t{0};
    REQUIRE(clingo_solve_handle_get(hnd, &res));
    REQUIRE(failed_invalid(clingo_solve_handle_wait(nullptr, 0, nullptr), "clingo_solve_handle_wait"));
    REQUIRE(failed_invalid(clingo_solve_handle_model(hnd, nullptr), "clingo_solve_handle_model"));
    REQUIRE(clingo_solve_handle_core(hnd, nullptr, nullptr));
    REQUIRE(failed_invalid(clingo_solve_handle_resume(nullptr), "clingo_solve_handle_resume"));
    clingo_solve_handle_free(hnd);
    clingo_solve_handle_free(nullptr);
    REQUIRE(freed == 4);
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-model") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    REQUIRE(clingo_control_parse_string(ctl, "a.", 2));
    auto ground_res = clingo_ground_result_t{};
    REQUIRE(clingo_control_ground(ctl, nullptr, 0, nullptr, nullptr, &ground_res));
    clingo_solve_handle_t *hnd = nullptr;
    REQUIRE(clingo_control_solve(ctl, clingo_solve_mode_yield, nullptr, 0, nullptr, nullptr, &hnd));
    clingo_model_t *mdl = nullptr;
    REQUIRE(clingo_solve_handle_model(hnd, &mdl));
    REQUIRE(mdl != nullptr);
    REQUIRE(failed_invalid(clingo_model_number(mdl, nullptr), "clingo_model_number"));
    REQUIRE(
        failed_invalid(clingo_model_symbols(mdl, clingo_show_type_shown, nullptr, nullptr), "clingo_model_symbols"));
    REQUIRE(
        failed_invalid(clingo_model_symbols(mdl, 16, [](auto...) { return true; }, nullptr), "clingo_model_symbols"));
    REQUIRE(clingo_model_cost(mdl, nullptr, nullptr));
    REQUIRE(failed_invalid(clingo_model_extend(mdl, nullptr, 1), "clingo_model_extend"));
    clingo_solve_control_t *sctl = nullptr;
    REQUIRE(clingo_model_control(mdl, &sctl));
    REQUIRE(failed_invalid(clingo_solve_control_add_clause(sctl, nullptr, 1), "clingo_solve_control_add_clause"));
    clingo_solve_handle_free(hnd);
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-backend") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    clingo_backend_t *bck = nullptr;
    REQUIRE(failed_invalid(clingo_control_backend(nullptr, &bck), "clingo_control_backend"));
    REQUIRE(clingo_control_backend(ctl, &bck));
    auto id = clingo_id_t{0};
    // empty sequences are fine but arrays must not be null if they are not empty
    REQUIRE(clingo_backend_theory_term_sequence(bck, clingo_theory_sequence_type_tuple, nullptr, 0, &id));
    REQUIRE(failed_invalid(clingo_backend_theory_term_sequence(bck, clingo_theory_sequence_type_tuple, nullptr, 1, &id),
                           "clingo_backend_theory_term_sequence"));
    REQUIRE(failed_invalid(clingo_backend_theory_term_sequence(bck, 42, nullptr, 0, &id),
                           "clingo_backend_theory_term_sequence"));
    REQUIRE(failed_invalid(clingo_backend_external(bck, 1, 42), "clingo_backend_external"));
    auto sym = clingo_symbol_t{0};
    REQUIRE(clingo_symbol_create_id(lib, "a", 1, true, &sym));
    REQUIRE(failed_invalid(clingo_backend_theory_atom(bck, sym, nullptr, 0, nullptr, 0, nullptr, nullptr),
                           "clingo_backend_theory_atom"));
    REQUIRE(failed_invalid(clingo_backend_rule(bck, false, nullptr, 1, nullptr, 0), "clingo_backend_rule"));
    // atoms and literals must be non-zero and within range
    auto zero_atom = clingo_atom_t{0};
    auto big_atom = static_cast<clingo_atom_t>(std::numeric_limits<clingo_literal_t>::max()) + 1;
    auto zero_lit = clingo_literal_t{0};
    auto min_lit = std::numeric_limits<clingo_literal_t>::min();
    auto zero_wlit = clingo_weighted_literal_t{0, 1};
    REQUIRE(failed_invalid(clingo_backend_rule(bck, false, &zero_atom, 1, nullptr, 0), "clingo_backend_rule"));
    REQUIRE(failed_invalid(clingo_backend_rule(bck, false, &big_atom, 1, nullptr, 0), "clingo_backend_rule"));
    REQUIRE(failed_invalid(clingo_backend_rule(bck, false, nullptr, 0, &zero_lit, 1), "clingo_backend_rule"));
    REQUIRE(failed_invalid(clingo_backend_assume(bck, &min_lit, 1), "clingo_backend_assume"));
    REQUIRE(failed_invalid(clingo_backend_minimize(bck, 0, &zero_wlit, 1), "clingo_backend_minimize"));
    // weights of weight rules must not be negative
    auto atom = clingo_atom_t{0};
    REQUIRE(clingo_backend_add_atom(bck, nullptr, &atom));
    auto neg_wlit = clingo_weighted_literal_t{static_cast<clingo_literal_t>(atom), -1};
    REQUIRE(failed_invalid(clingo_backend_weight_rule(bck, false, nullptr, 0, 0, &neg_wlit, 1),
                           "clingo_backend_weight_rule"));
    // minimize weights must be negatable
    auto min_wlit =
        clingo_weighted_literal_t{static_cast<clingo_literal_t>(atom), std::numeric_limits<clingo_weight_t>::min()};
    REQUIRE(failed_invalid(clingo_backend_minimize(bck, 0, &min_wlit, 1), "clingo_backend_minimize"));
    REQUIRE(failed_invalid(clingo_backend_external(bck, 0, clingo_external_type_free), "clingo_backend_external"));
    REQUIRE(failed_invalid(clingo_backend_acyc_edge(bck, -1, 0, nullptr, 0), "clingo_backend_acyc_edge"));
    REQUIRE(clingo_backend_close(bck));
    REQUIRE(clingo_backend_close(bck));
    REQUIRE(clingo_backend_close(nullptr));
    REQUIRE(!clingo_backend_rule(bck, false, nullptr, 0, nullptr, 0));
    REQUIRE(error_code() == clingo_result_logic);
    REQUIRE(error_message() == "backend is closed");
    clingo_clear_error();
    clingo_backend_free(bck);
    clingo_backend_free(nullptr);
    clingo_symbol_release(sym);
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-base") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    REQUIRE(clingo_control_parse_string(ctl, "p(1). #show q(X) : p(X).", 24));
    auto part = clingo_part_t{"base", 4, nullptr, 0};
    auto ground_res = clingo_ground_result_t{};
    REQUIRE(clingo_control_ground(ctl, &part, 1, nullptr, nullptr, &ground_res));
    clingo_base_t const *base = nullptr;
    REQUIRE(clingo_control_base(ctl, &base));
    auto size = size_t{0};
    REQUIRE(clingo_base_atoms_size(base, &size));
    REQUIRE(size == 1);
    REQUIRE(clingo_base_atoms_at(base, 0, nullptr, nullptr));
    REQUIRE(failed_range(clingo_base_atoms_at(base, 1, nullptr, nullptr), "clingo_base_atoms_at"));
    auto sig = clingo_signature_t{nullptr, 1, 0, true};
    REQUIRE(failed_invalid(clingo_base_atoms_find(base, &sig, nullptr, nullptr), "clingo_base_atoms_find"));
    clingo_term_base_t const *terms = nullptr;
    REQUIRE(clingo_base_terms(base, &terms));
    REQUIRE(clingo_term_base_condition(terms, 0, nullptr, nullptr, &size));
    REQUIRE(size == 1);
    REQUIRE(
        failed_range(clingo_term_base_condition(terms, 1, nullptr, nullptr, nullptr), "clingo_term_base_condition"));
    auto sym = clingo_symbol_t{0};
    REQUIRE(failed_range(clingo_term_base_symbol(terms, 1, &sym), "clingo_term_base_symbol"));
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-config") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    clingo_config_t *cfg = nullptr;
    REQUIRE(clingo_control_config(ctl, &cfg));
    auto root = clingo_id_t{0};
    REQUIRE(clingo_config_root(cfg, &root));
    auto key = clingo_id_t{0};
    REQUIRE(clingo_config_map_at(cfg, root, "solve.models", 12, &key, nullptr));
    auto size = size_t{0};
    REQUIRE(failed_invalid(clingo_config_array_size(cfg, key, &size), "clingo_config_array_size"));
    auto freed = 0;
    auto entry = clingo_config_entry_t{nullptr, nullptr, nullptr, Logger::free};
    // the entry data is freed also if the arguments are invalid
    REQUIRE(failed_invalid(clingo_config_add(cfg, root, nullptr, 0, nullptr, 0, &entry, &freed), "clingo_config_add"));
    REQUIRE(freed == 1);
    REQUIRE(failed_invalid(clingo_config_add(cfg, root, "x", 1, nullptr, 1, &entry, &freed), "clingo_config_add"));
    REQUIRE(freed == 2);
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-stats") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    clingo_stats_t const *stats = nullptr;
    REQUIRE(clingo_control_stats(ctl, &stats));
    auto root = uint64_t{0};
    REQUIRE(clingo_stats_root(stats, &root));
    REQUIRE(failed_invalid(clingo_stats_to_string(stats, root, nullptr), "clingo_stats_to_string"));
    auto found = false;
    REQUIRE(failed_invalid(clingo_stats_map_has_subkey(stats, root, nullptr, 1, nullptr, &found),
                           "clingo_stats_map_has_subkey"));
    REQUIRE(clingo_stats_map_has_subkey(stats, root, "x", 1, nullptr, &found));
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-extend") {
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_control_t *ctl = nullptr;
    REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
    auto freed = 0;
    SECTION("propagator") {
        auto prop = clingo_propagator_t{};
        prop.free = Logger::free;
        // the propagator data is freed also if the arguments are invalid
        REQUIRE(failed_invalid(clingo_control_register_propagator(nullptr, &prop, &freed),
                               "clingo_control_register_propagator"));
        REQUIRE(freed == 1);
        REQUIRE(clingo_control_register_propagator(ctl, &prop, &freed));
        REQUIRE(freed == 1);
        clingo_control_release(ctl);
        ctl = nullptr;
        REQUIRE(freed == 2);
    }
    SECTION("script") {
        auto script = clingo_script_t{};
        script.free = Logger::free;
        // the script data is freed also if the arguments are invalid
        REQUIRE(failed_invalid(clingo_script_register(lib, &script, &freed), "clingo_script_register"));
        REQUIRE(freed == 1);
    }
    SECTION("observe") {
        REQUIRE(failed_invalid(clingo_control_write_aspif(ctl, nullptr, 0, 32), "clingo_control_write_aspif"));
        REQUIRE(clingo_control_write_aspif(ctl, nullptr, 0, clingo_write_aspif_mode_preamble));
    }
    clingo_control_release(ctl);
    clingo_lib_release(lib);
}

TEST_CASE("c-api-lifetime") {
    SECTION("control outlives library handle") {
        // the control holds the last reference to the library and releases it
        // after symbols referenced by the control have been released
        clingo_lib_t *lib = nullptr;
        REQUIRE(clingo_lib_new(clingo_lib_flags_fast_release, &lib));
        clingo_control_t *ctl = nullptr;
        REQUIRE(clingo_control_new(lib, nullptr, 0, nullptr, &ctl));
        clingo_lib_release(lib);
        auto prg = std::string_view{R"({ p("a long string") }. #show r("another long string") : p(_). #show p/1.)"};
        REQUIRE(clingo_control_parse_string(ctl, prg.data(), prg.size()));
        auto part = clingo_part_t{"base", 4, nullptr, 0};
        auto ground_res = clingo_ground_result_t{};
        REQUIRE(clingo_control_ground(ctl, &part, 1, nullptr, nullptr, &ground_res));
        // writing symbols makes the control reference the shown symbols
        REQUIRE(clingo_control_write_aspif(ctl, nullptr, 0,
                                           clingo_write_aspif_mode_symbols | clingo_write_aspif_mode_preprocess));
        clingo_control_release(ctl);
    }
}

TEST_CASE("c-api-import") {
    auto to_string = [](auto const &print) {
        clingo_string_builder_t *bld = nullptr;
        REQUIRE(clingo_string_builder_new(&bld));
        REQUIRE(print(bld));
        auto str = clingo_string_t{};
        REQUIRE(clingo_string_builder_string(bld, &str));
        auto res = std::string{str.data, str.size};
        clingo_string_builder_free(bld);
        return res;
    };
    clingo_lib_t *lib_a = nullptr;
    clingo_lib_t *lib_b = nullptr;
    REQUIRE(clingo_lib_new(0, &lib_a));
    REQUIRE(clingo_lib_new(0, &lib_b));

    SECTION("symbol") {
        auto make = [](clingo_lib_t *lib) {
            auto args = std::vector<clingo_symbol_t>(4);
            auto id = clingo_symbol_t{};
            REQUIRE(clingo_symbol_create_string(lib, "x", 1, args.data()));
            REQUIRE(clingo_symbol_create_id(lib, "b", 1, true, &id));
            auto tup = std::array<clingo_symbol_t, 2>{clingo_symbol_create_number(1), id};
            REQUIRE(clingo_symbol_create_tuple(lib, tup.data(), tup.size(), &args[1]));
            REQUIRE(clingo_symbol_create_number_str(lib, "100000000000", 12, &args[2]));
            REQUIRE(clingo_symbol_create_function(lib, "g", 1, nullptr, 0, false, &args[3]));
            auto res = clingo_symbol_t{};
            REQUIRE(clingo_symbol_create_function(lib, "f", 1, args.data(), args.size(), true, &res));
            clingo_symbol_release(id);
            for (auto arg : args) {
                clingo_symbol_release(arg);
            }
            return res;
        };
        auto sym_a = make(lib_a);
        auto sym_i = clingo_symbol_t{};
        REQUIRE(clingo_symbol_import(lib_b, sym_a, &sym_i));
        clingo_symbol_release(sym_a);
        clingo_lib_release(lib_a);
        // the imported symbol is the same as the one constructed in the target library
        auto sym_b = make(lib_b);
        REQUIRE(sym_i == sym_b);
        REQUIRE(to_string([&](auto *bld) { return clingo_symbol_to_string(sym_i, bld); }) ==
                R"(f("x",(1,b),100000000000,-g))");
        clingo_symbol_release(sym_i);
        clingo_symbol_release(sym_b);
    }
    SECTION("ast") {
        auto const *prg = "#const n = 2.\n"
                          "#program step(k).\n"
                          "p(1..n; \"s\"; f(x, (1, 2)); -q(k)).\n"
                          "a(X) :- p(X), not q(X), X != 3, #count { Y : p(Y) } > 1.\n"
                          "{ b(X) : p(X) } = 1 :- a(_).\n"
                          "x(f\"{X:>5}!\") :- p(X).\n"
                          "#show p/1.\n"
                          "#show -q/1.\n"
                          "#project a/1.\n"
                          "#defined c/2.\n"
                          "#external e(1). [true]\n"
                          "#heuristic a(X) : p(X). [1@2, sign]\n"
                          "#minimize { 1@2,X : a(X) }.\n"
                          ":~ a(X). [X@1]\n"
                          "#edge (1,2) : p(1).\n"
                          "#theory t { term { + : 1, binary, left }; &a/0 : term, any }.\n"
                          "&a { 1 + 2 : p(1) }.\n";
        struct Data {
            clingo_lib_t *lib;
            std::vector<clingo_ast_t *> asts;
        };
        auto import = [](clingo_ast_t *ast, void *data) -> bool {
            auto &dat = *static_cast<Data *>(data);
            dat.asts.emplace_back(nullptr);
            return clingo_ast_import(dat.lib, ast, &dat.asts.back());
        };
        auto copy = [](clingo_ast_t *ast, void *data) -> bool {
            auto &dat = *static_cast<Data *>(data);
            dat.asts.emplace_back(nullptr);
            return clingo_ast_copy(ast, &dat.asts.back());
        };
        auto imported = Data{lib_b, {}};
        REQUIRE(clingo_ast_parse_string(lib_a, prg, std::strlen(prg), nullptr, nullptr, import, &imported));
        clingo_lib_release(lib_a);
        // the imported ASTs are equal to the ASTs parsed with the target library
        auto parsed = Data{lib_b, {}};
        REQUIRE(clingo_ast_parse_string(lib_b, prg, std::strlen(prg), nullptr, nullptr, copy, &parsed));
        REQUIRE(imported.asts.size() == parsed.asts.size());
        for (size_t i = 0; i < parsed.asts.size(); ++i) {
            REQUIRE(clingo_ast_equal(imported.asts[i], parsed.asts[i]));
            auto str_i = to_string([&](auto *bld) { return clingo_ast_to_string(imported.asts[i], bld); });
            auto str_p = to_string([&](auto *bld) { return clingo_ast_to_string(parsed.asts[i], bld); });
            REQUIRE(str_i == str_p);
        }
        clingo_location_t const *loc = nullptr;
        REQUIRE(clingo_ast_attribute_get_location(imported.asts.back(), clingo_ast_attribute_location, &loc));
        auto file = clingo_string_t{};
        clingo_position_file(clingo_location_begin(loc), &file);
        REQUIRE(std::string_view{file.data, file.size} == "<string>");
        for (auto *ast : imported.asts) {
            clingo_ast_free(ast);
        }
        for (auto *ast : parsed.asts) {
            clingo_ast_free(ast);
        }
        clingo_ast_t *none = nullptr;
        REQUIRE(clingo_ast_import(lib_b, nullptr, &none));
        REQUIRE(none == nullptr);
    }

    clingo_lib_release(lib_b);
    clingo_lib_release(nullptr);
}

TEST_CASE("c-api-file-names") {
    // File names in locations are kept alive by the library. Positions,
    // locations, and ASTs handed out via the API keep a released library alive.
    auto file = [](clingo_position_t const *pos) {
        auto str = clingo_string_t{};
        clingo_position_file(pos, &str);
        return std::string{str.data, str.size};
    };
    clingo_lib_t *lib = nullptr;
    REQUIRE(clingo_lib_new(0, &lib));
    clingo_position_t const *begin = nullptr;
    clingo_position_t const *end = nullptr;
    REQUIRE(clingo_position_new(lib, "a.lp", 4, 1, 2, &begin));
    REQUIRE(clingo_position_new(lib, "b.lp", 4, 3, 4, &end));
    clingo_location_t const *loc = nullptr;
    REQUIRE(clingo_location_new(begin, end, &loc));
    clingo_position_free(begin);
    clingo_position_free(end);

    SECTION("location") {
        // only the copied location keeps the released library alive
        clingo_location_t const *copy = nullptr;
        REQUIRE(clingo_location_copy(loc, &copy));
        clingo_location_free(loc);
        clingo_lib_release(lib);
        REQUIRE(file(clingo_location_begin(copy)) == "a.lp");
        REQUIRE(file(clingo_location_end(copy)) == "b.lp");
        clingo_location_free(copy);
    }
    SECTION("ast") {
        // only the AST, which holds no strings besides the file names in its
        // location, keeps the released library alive
        auto value = clingo_ast_value_t{};
        value.type = clingo_ast_value_type_location;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access)
        value.location = loc;
        clingo_ast_t *ast = nullptr;
        REQUIRE(clingo_ast_construct(lib, clingo_ast_type_projection, &value, 1, &ast));
        clingo_location_free(loc);
        clingo_lib_release(lib);
        clingo_location_t const *ast_loc = nullptr;
        REQUIRE(clingo_ast_attribute_get_location(ast, clingo_ast_attribute_location, &ast_loc));
        REQUIRE(file(clingo_location_begin(ast_loc)) == "a.lp");
        REQUIRE(file(clingo_location_end(ast_loc)) == "b.lp");
        clingo_ast_free(ast);
    }

    // run the cleanup of libraries kept for later
    clingo_lib_release(nullptr);
}

} // namespace Clingo::Test

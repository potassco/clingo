#include <clingo/backend.h>

#include <clingo/control/solver.hh>

#include <clingo/output/backend.hh>

#include <clingo/core/backend.hh>

#include "control.hh" // IWYU pragma: keep
#include "lib.hh"

#include <algorithm>
#include <limits>
#include <vector>

namespace CppClingo::CAPI {

namespace {

auto cpp_cast(clingo_backend_t *backend) {
    // NOLINTNEXTLINE
    return reinterpret_cast<CppClingo::Control::BackendHandle *>(backend);
}

//! Get the program backend or nullptr if changes are discarded.
auto get_backend(clingo_backend_t *backend) -> CppClingo::ProgramBackend * {
    return cpp_cast(backend)->backend();
}

//! Get the theory or nullptr if changes are discarded.
auto get_theory(clingo_backend_t *backend) -> CppClingo::Output::TheoryData * {
    return get_backend(backend) != nullptr ? &cpp_cast(backend)->theory() : nullptr;
}

//! Check that the given value is a valid atom.
auto valid_atom(clingo_atom_t atom) -> bool {
    return atom > 0 && atom <= static_cast<clingo_atom_t>(CppClingo::prg_lit_max);
}

//! Check that the given value is a valid literal.
auto valid_lit(clingo_literal_t lit) -> bool {
    return lit != 0 && lit >= CppClingo::prg_lit_min;
}

//! Check and convert the given atoms.
auto map_atoms(clingo_atom_t const *atoms, size_t size, std::source_location loc = std::source_location::current())
    -> std::vector<CppClingo::prg_lit_t> {
    auto span = std::span{atoms, size};
    require(std::ranges::all_of(span, valid_atom), loc);
    return {span.begin(), span.end()};
}

//! Check the given literals.
auto map_lits(clingo_literal_t const *lits, size_t size, std::source_location loc = std::source_location::current())
    -> CppClingo::PrgLitSpan {
    auto span = std::span{lits, size};
    require(std::ranges::all_of(span, valid_lit), loc);
    return span;
}

//! Check and convert the given weighted literals.
auto map_wlits(clingo_weighted_literal_t const *lits, size_t size,
               std::source_location loc = std::source_location::current()) -> CppClingo::WeightedPrgLitVec {
    auto span = std::span{lits, size};
    require(std::ranges::all_of(span, [](auto const &x) { return valid_lit(x.literal); }), loc);
    auto ret = CppClingo::WeightedPrgLitVec{};
    ret.reserve(size);
    for (auto const &[lit, weight] : span) {
        ret.emplace_back(lit, weight);
    }
    return ret;
}

auto get_store(clingo_backend_t *backend) -> CppClingo::SymbolStore & {
    return cpp_cast(backend)->store();
}

auto map(clingo_external_type_e type, std::source_location loc = std::source_location::current())
    -> CppClingo::ExternalType {
    switch (type) {
        case clingo_external_type_false: {
            return CppClingo::ExternalType::false_;
        }
        case clingo_external_type_true: {
            return CppClingo::ExternalType::true_;
        }
        case clingo_external_type_free: {
            return CppClingo::ExternalType::free;
        }
        case clingo_external_type_release: {
            return CppClingo::ExternalType::release;
        }
    }
    fail_invalid(loc);
}

auto map(clingo_heuristic_type_e type, std::source_location loc = std::source_location::current())
    -> CppClingo::HeuristicType {
    switch (type) {
        case clingo_heuristic_type_factor: {
            return CppClingo::HeuristicType::factor;
        }
        case clingo_heuristic_type_false: {
            return CppClingo::HeuristicType::false_;
        }
        case clingo_heuristic_type_true: {
            return CppClingo::HeuristicType::true_;
        }
        case clingo_heuristic_type_init: {
            return CppClingo::HeuristicType::init;
        }
        case clingo_heuristic_type_level: {
            return CppClingo::HeuristicType::level;
        }
        case clingo_heuristic_type_sign: {
            return CppClingo::HeuristicType::sign;
        }
    }
    fail_invalid(loc);
}

auto map(clingo_theory_sequence_type_e type, std::source_location loc = std::source_location::current())
    -> CppClingo::TheoryTermTupleType {
    switch (type) {
        case clingo_theory_sequence_type_tuple: {
            return CppClingo::TheoryTermTupleType::tuple;
        }
        case clingo_theory_sequence_type_list: {
            return CppClingo::TheoryTermTupleType::list;
        }
        case clingo_theory_sequence_type_set: {
            return CppClingo::TheoryTermTupleType::set;
        }
    }
    fail_invalid(loc);
}

} // namespace

} // namespace CppClingo::CAPI

using namespace CppClingo::CAPI;

extern "C" auto clingo_control_backend(clingo_control_t *control, clingo_backend_t **backend) -> bool {
    CLINGO_TRY {
        require(not_null(control, backend));
        // NOLINTNEXTLINE
        *backend = reinterpret_cast<clingo_backend_t *>(control->slv->backend().release());
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_close(clingo_backend_t *backend) -> bool {
    CLINGO_TRY {
        if (backend != nullptr) {
            cpp_cast(backend)->close();
        }
    }
    CLINGO_CATCH;
}

extern "C" void clingo_backend_free(clingo_backend_t *backend) {
    delete cpp_cast(backend); // NOLINT(cppcoreguidelines-owning-memory)
}

extern "C" auto clingo_backend_rule(clingo_backend_t *backend, bool choice, clingo_atom_t const *head, size_t head_size,
                                    clingo_literal_t const *body, size_t body_size) -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_span(head, head_size) && valid_span(body, body_size));
        auto atoms = map_atoms(head, head_size);
        auto lits = map_lits(body, body_size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->rule(atoms, lits, choice);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_weight_rule(clingo_backend_t *backend, bool choice, clingo_atom_t const *head,
                                           size_t head_size, clingo_weight_t lower_bound,
                                           clingo_weighted_literal_t const *body, size_t body_size) -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_span(head, head_size) && valid_span(body, body_size));
        require(std::ranges::all_of(std::span{body, body_size}, [](auto const &x) { return x.weight >= 0; }));
        auto atoms = map_atoms(head, head_size);
        auto wlits = map_wlits(body, body_size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            // NOTE: the body is trivially satisfied for non-positive bounds
            if (lower_bound > 0) {
                bck->bd_aggr(atoms, wlits, lower_bound, choice);
            } else {
                bck->rule(atoms, {}, choice);
            }
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_minimize(clingo_backend_t *backend, clingo_weight_t priority,
                                        clingo_weighted_literal_t const *literals, size_t size) -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_span(literals, size));
        // NOTE: negative weights are negated by clasp and the smodels format
        require(std::ranges::all_of(std::span{literals, size}, [](auto const &x) {
            return x.weight != std::numeric_limits<clingo_weight_t>::min();
        }));
        auto wlits = map_wlits(literals, size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->minimize(priority, wlits);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_project(clingo_backend_t *backend, clingo_atom_t const *atoms, size_t size) -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_span(atoms, size));
        auto lits = map_atoms(atoms, size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->project(lits);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_external(clingo_backend_t *backend, clingo_atom_t atom, clingo_external_type_t type)
    -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_atom(atom));
        auto val = map(static_cast<clingo_external_type_e>(type));
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->external(static_cast<CppClingo::prg_lit_t>(atom), val);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_assume(clingo_backend_t *backend, clingo_literal_t const *literals, size_t size)
    -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_span(literals, size));
        auto lits = map_lits(literals, size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->assume(lits);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_heuristic(clingo_backend_t *backend, clingo_atom_t atom, clingo_heuristic_type_t type,
                                         int weight, unsigned priority, clingo_literal_t const *condition, size_t size)
    -> bool {
    CLINGO_TRY {
        require(backend != nullptr && valid_atom(atom) && valid_span(condition, size) &&
                priority <= static_cast<unsigned>(std::numeric_limits<int32_t>::max()));
        auto mod = map(static_cast<clingo_heuristic_type_e>(type));
        auto lits = map_lits(condition, size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->heuristic(static_cast<CppClingo::prg_lit_t>(atom), weight, static_cast<int32_t>(priority), mod, lits);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_acyc_edge(clingo_backend_t *backend, int node_u, int node_v,
                                         clingo_literal_t const *condition, size_t size) -> bool {
    CLINGO_TRY {
        require(backend != nullptr && node_u >= 0 && node_v >= 0 && valid_span(condition, size));
        auto lits = map_lits(condition, size);
        if (auto *bck = get_backend(backend); bck != nullptr) {
            bck->edge(static_cast<CppClingo::prg_id_t>(node_u), static_cast<CppClingo::prg_id_t>(node_v), lits);
        }
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_add_atom(clingo_backend_t *backend, clingo_symbol_t const *symbol, clingo_atom_t *atom)
    -> bool {
    CLINGO_TRY {
        require(not_null(backend, atom));
        *atom = symbol != nullptr ? cpp_cast(backend)->add_atom(*cpp_cast(symbol)) : cpp_cast(backend)->new_atom();
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_term_number(clingo_backend_t *backend, int number, clingo_id_t *term_id) -> bool {
    CLINGO_TRY {
        require(not_null(backend, term_id));
        auto *thy = get_theory(backend);
        *term_id = thy != nullptr ? thy->num(number) : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_term_string(clingo_backend_t *backend, char const *string, size_t size,
                                                  clingo_id_t *term_id) -> bool {
    CLINGO_TRY {
        require(not_null(backend, term_id) && valid_span(string, size));
        auto *thy = get_theory(backend);
        *term_id = thy != nullptr ? thy->str(*get_store(backend).string(std::string_view{string, size})) : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_term_symbol(clingo_backend_t *backend, clingo_symbol_t symbol,
                                                  clingo_id_t *term_id) -> bool {
    CLINGO_TRY {
        require(not_null(backend, term_id));
        auto *thy = get_theory(backend);
        *term_id = thy != nullptr ? thy->sym(*cpp_cast(&symbol)) : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_term_sequence(clingo_backend_t *backend, clingo_theory_sequence_type_t type,
                                                    clingo_id_t const *arguments, size_t size, clingo_id_t *term_id)
    -> bool {
    CLINGO_TRY {
        require(not_null(backend, term_id) && valid_span(arguments, size));
        auto seq = map(static_cast<clingo_theory_sequence_type_e>(type));
        auto *thy = get_theory(backend);
        *term_id = thy != nullptr ? thy->tup(seq, std::span{arguments, size}) : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_term_function(clingo_backend_t *backend, char const *name, size_t name_size,
                                                    clingo_id_t const *arguments, size_t arguments_size,
                                                    clingo_id_t *term_id) -> bool {
    CLINGO_TRY {
        require(not_null(backend, arguments, term_id) && valid_span(name, name_size) && arguments_size > 0);
        auto *thy = get_theory(backend);
        *term_id = thy != nullptr
                       ? thy->fun(*get_store(backend).string({name, name_size}), std::span{arguments, arguments_size})
                       : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_element(clingo_backend_t *backend, clingo_id_t const *tuple, size_t tuple_size,
                                              clingo_literal_t const *condition, size_t condition_size,
                                              clingo_id_t *element_id) -> bool {
    CLINGO_TRY {
        require(not_null(backend, element_id) && valid_span(tuple, tuple_size) &&
                valid_span(condition, condition_size));
        auto lits = map_lits(condition, condition_size);
        auto *thy = get_theory(backend);
        *element_id = thy != nullptr ? thy->elem(std::span{tuple, tuple_size}, lits) : 0;
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_backend_theory_atom(clingo_backend_t *backend, clingo_symbol_t name, clingo_id_t const *elements,
                                           size_t size, clingo_string_t *operator_name, clingo_id_t right_hand_side_id,
                                           clingo_atom_t const *atom_in, clingo_atom_t *atom_out) -> bool {
    CLINGO_TRY {
        require(not_null(backend, atom_out) && valid_span(elements, size));
        require(operator_name == nullptr || valid_span(operator_name->data, operator_name->size));
        require(atom_in == nullptr || *atom_in == 0 || valid_atom(*atom_in));
        auto op = CppClingo::SharedString{};
        auto guard = std::optional<std::pair<CppClingo::String, clingo_id_t>>{};
        if (operator_name != nullptr) {
            op = get_store(backend).string(std::string_view{operator_name->data, operator_name->size});
            guard.emplace(*op, right_hand_side_id);
        }
        auto new_atom = [&] { return atom_in != nullptr ? *atom_in : cpp_cast(backend)->new_atom(); };
        auto *thy = get_theory(backend);
        *atom_out = thy != nullptr ? thy->atom(new_atom, *cpp_cast(&name), std::span{elements, size}, std::move(guard))
                                   : new_atom();
    }
    CLINGO_CATCH;
}

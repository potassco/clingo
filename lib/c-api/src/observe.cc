#include <clingo/backend.h>
#include <clingo/observe.h>

#include <clingo/control/base.hh>
#include <clingo/control/controller.hh>

#include <potassco/aspif.h>

#include <clasp/logic_program.h>

#include "control.hh" // IWYU pragma: keep
#include "lib.hh"

#include <clingo/util/compiler.hh>
#include <clingo/util/string.hh>

#include <filesystem>
#include <fstream>

using namespace CppClingo::CAPI;

namespace CppClingo::CAPI {
namespace {

//! Get the program passed to clasp, which does not exist if the program is converted.
auto solver_program(clingo_control_t *control) -> Clasp::Asp::LogicProgram & {
    auto const *prg = control->controller->base().clasp_program();
    if (prg == nullptr) {
        throw std::runtime_error("not in solving mode");
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    return const_cast<Clasp::Asp::LogicProgram &>(*prg);
}

auto map(Potassco::WeightLitSpan lits) -> clingo_weighted_literal_t * {
    // NOTE: a reinterpret_cast should be safe as well
    thread_local auto ret = std::vector<clingo_weighted_literal_t>{};
    ret.clear();
    for (auto const &lit : lits) {
        ret.emplace_back(lit.lit, lit.weight);
    }
    return ret.data();
}

auto map(Potassco::TruthValue val) -> clingo_external_type_t {
    switch (val) {
        case Potassco::TruthValue::false_: {
            return clingo_external_type_false;
        }
        case Potassco::TruthValue::true_: {
            return clingo_external_type_true;
        }
        case Potassco::TruthValue::free: {
            return clingo_external_type_free;
        }
        case Potassco::TruthValue::release: {
            return clingo_external_type_release;
        }
    }
    CppClingo::Util::unreachable();
}

auto map(Potassco::DomModifier val) -> clingo_heuristic_type_t {
    switch (val) {
        case Potassco::DomModifier::factor: {
            return clingo_heuristic_type_factor;
        }
        case Potassco::DomModifier::false_: {
            return clingo_heuristic_type_false;
        }
        case Potassco::DomModifier::init: {
            return clingo_heuristic_type_init;
        }
        case Potassco::DomModifier::level: {
            return clingo_heuristic_type_level;
        }
        case Potassco::DomModifier::sign: {
            return clingo_heuristic_type_sign;
        }
        case Potassco::DomModifier::true_: {
            return clingo_heuristic_type_true;
        }
    }
    CppClingo::Util::unreachable();
}

class Observer : public Potassco::AbstractProgram {
  public:
    Observer(clingo_base_t const &base, clingo_observer_t const &obs, void *data)
        : base_{&base}, obs_{&obs}, data_{data} {}
    void initProgram(bool incremental) override {
        if (obs_->init_program != nullptr) {
            handle_error(obs_->init_program(incremental, data_));
        }
    }
    void beginStep() override {
        if (obs_->init_program != nullptr) {
            handle_error(obs_->begin_step(data_));
        }
    }

    void rule(Potassco::HeadType ht, Potassco::AtomSpan head, Potassco::LitSpan body) override {
        if (obs_->rule != nullptr) {
            handle_error(obs_->rule(ht == Potassco::HeadType::choice, head.data(), head.size(), body.data(),
                                    body.size(), data_));
        }
    }
    void rule(Potassco::HeadType ht, Potassco::AtomSpan head, Potassco::Weight_t bound,
              Potassco::WeightLitSpan body) override {
        if (obs_->weight_rule != nullptr) {
            handle_error(obs_->weight_rule(ht == Potassco::HeadType::choice, head.data(), head.size(), bound, map(body),
                                           body.size(), data_));
        }
    }
    void minimize(Potassco::Weight_t prio, Potassco::WeightLitSpan lits) override {
        if (obs_->minimize != nullptr) {
            handle_error(obs_->minimize(prio, map(lits), lits.size(), data_));
        }
    }

    void project(Potassco::AtomSpan atoms) override {
        if (obs_->project != nullptr) {
            handle_error(obs_->project(atoms.data(), atoms.size(), data_));
        }
    }
    void external(Potassco::Atom_t a, Potassco::TruthValue v) override {
        if (obs_->external != nullptr) {
            handle_error(obs_->external(a, map(v), data_));
        }
    }
    void assume(Potassco::LitSpan lits) override {
        if (obs_->assume != nullptr) {
            handle_error(obs_->assume(lits.data(), lits.size(), data_));
        }
    }
    void heuristic(Potassco::Atom_t a, Potassco::DomModifier t, int weight, unsigned prio,
                   Potassco::LitSpan condition) override {
        if (obs_->heuristic != nullptr) {
            handle_error(obs_->heuristic(a, map(t), weight, prio, condition.data(), condition.size(), data_));
        }
    }
    void acycEdge(int s, int t, Potassco::LitSpan condition) override {
        if (obs_->acyc_edge != nullptr) {
            handle_error(obs_->acyc_edge(s, t, condition.data(), condition.size(), data_));
        }
    }

    void endStep() override {
        if (obs_->end_step != nullptr) {
            handle_error(obs_->end_step(base_, data_));
        }
    }

    // NOTE: the functions below are currently not used because there are other
    // means to inspect atoms and theory data.
    void outputAtom([[maybe_unused]] Potassco::Atom_t a, [[maybe_unused]] std::string_view str) override {}
    void outputTerm([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] std::string_view str) override {}
    void output([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] Potassco::LitSpan condition) override {}

    void theoryTerm([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] int number) override {}
    void theoryTerm([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] std::string_view name) override {}
    void theoryTerm([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] int cId,
                    [[maybe_unused]] Potassco::IdSpan args) override {}
    void theoryElement([[maybe_unused]] Potassco::Id_t elementId, [[maybe_unused]] Potassco::IdSpan terms,
                       [[maybe_unused]] Potassco::LitSpan cond) override {}
    void theoryAtom([[maybe_unused]] Potassco::Id_t atomOrZero, [[maybe_unused]] Potassco::Id_t termId,
                    [[maybe_unused]] Potassco::IdSpan elements) override {}
    void theoryAtom([[maybe_unused]] Potassco::Id_t atomOrZero, [[maybe_unused]] Potassco::Id_t termId,
                    [[maybe_unused]] Potassco::IdSpan elements, [[maybe_unused]] Potassco::Id_t op,
                    [[maybe_unused]] Potassco::Id_t rhs) override {}

  private:
    clingo_base_t const *base_;
    clingo_observer_t const *obs_;
    void *data_;
};

class ExtendedAspifWriter : public Potassco::AspifOutput {
  public:
    ExtendedAspifWriter(SymbolTable &sym_tab, CppClingo::Control::BaseView &view, std::ostream &out)
        : Potassco::AspifOutput{out}, sym_tab_{&sym_tab} {
        sym_tab_->init(view, out);
    }
    void initProgram(bool inc) override {
        sym_tab_->out() << "asp 2 0 0";
        if (inc) {
            sym_tab_->out() << " incremental";
        }
        sym_tab_->out() << " symbols\n";
    }

    //! Disable output table.
    void outputAtom([[maybe_unused]] Potassco::Atom_t a, [[maybe_unused]] std::string_view str) override {}
    //! Disable output table.
    void outputTerm([[maybe_unused]] Potassco::Id_t termId, [[maybe_unused]] std::string_view str) override {}
    //! Output shown term ids before outputting their conditions.
    void beginStep() override {
        AspifOutput::beginStep();
        sym_tab_->begin_step();
    }
    //! Output shown atoms before the end step directive.
    void endStep() override {
        sym_tab_->end_step();
        AspifOutput::endStep();
    }

  private:
    SymbolTable *sym_tab_;
};

} // namespace

void SymbolTable::init(CppClingo::Control::BaseView &view, std::ostream &out) {
    buf_.clear();
    view_ = &view;
    out_ = &out;
}

void SymbolTable::begin_step() {
    for (auto const &[sym, id] : view_->term_base()) {
        auto &state = output(*sym);
        if (state.term == 0) {
            state.term = 1;
            *out_ << "4 1 " << state.index << " " << id << "\n";
        }
    }
}

void SymbolTable::end_step() {
    for (auto const &[sig, base] : view_->bases().atoms()) {
        // NOTE: at this point non-empty bases should be either shown or not.
        if (base->num_shown() == 0) {
            continue;
        }
        for (size_t i = 0, e = base->size(); i != e; ++i) {
            auto it = base->nth(i);
            auto &state = output(it.key());
            if (state.atom == 0) {
                state.atom = 1;
                *out_ << "4 0 " << state.index << " " << it.value().id << "\n";
            }
        }
    }
}

auto SymbolTable::output(CppClingo::Symbol const &sym) -> State & {
    auto [it, ins] = done_.try_emplace(sym);
    if (ins) {
        switch (sym.type()) {
            case CppClingo::SymbolType::inf: {
                auto id = it.value().index = ids_++;
                *out_ << "4 3 " << id << " 0\n";
                break;
            }
            case CppClingo::SymbolType::sup: {
                auto id = it.value().index = ids_++;
                *out_ << "4 3 " << id << " 1" << "\n";
                break;
            }
            case CppClingo::SymbolType::number: {
                auto id = it.value().index = ids_++;
                *out_ << "4 4 " << id << " " << sym.num() << "\n";
                break;
            }
            case CppClingo::SymbolType::string: {
                auto id = it.value().index = ids_++;
                auto str = sym.str().view();
                *out_ << "4 5 " << id << " " << str.size() << " " << str << "\n";
                break;
            }
            case CppClingo::SymbolType::tuple: {
                auto args = sym.args();
                auto size = static_cast<std::ptrdiff_t>(buf_.size());
                for (auto const &arg : args) {
                    buf_.push_back(output(arg).index);
                }
                // NOTE: the iterator might have been invalidated above
                it = done_.find(sym);
                auto id = it.value().index = ids_++;
                *out_ << "4 6 " << id << " " << args.size();
                for (auto const &arg : std::span{buf_.begin() + size, buf_.end()}) {
                    *out_ << " " << arg;
                }
                buf_.resize(size);
                *out_ << "\n";
                break;
            }
            case CppClingo::SymbolType::function: {
                auto args = sym.args();
                auto size = static_cast<std::ptrdiff_t>(buf_.size());
                // NOTE: conversion from string to symbol is fast
                size_t name = output(CppClingo::SymbolStore::str_ref(sym.name())).index;
                for (auto const &arg : args) {
                    buf_.push_back(output(arg).index);
                }
                // NOTE: the iterator might have been invalidated above
                it = done_.find(sym);
                auto id = it.value().index = ids_++;
                *out_ << "4 7 " << id << " " << (sym.has_classical_sign() ? 1 : 0) << " " << name << " " << args.size();
                for (auto const &arg : std::span{buf_.begin() + size, buf_.end()}) {
                    *out_ << " " << arg;
                }
                buf_.resize(size);
                *out_ << "\n";
                break;
            }
        }
    }
    return it.value();
}

} // namespace CppClingo::CAPI

extern "C" auto clingo_control_observe(clingo_control_t *control, clingo_observer_t const *observer, void *data,
                                       bool preprocess) -> bool {
    CLINGO_TRY {
        require(not_null(control, observer));
        auto &prg = solver_program(control);
        if (preprocess) {
            prg.endProgram();
        }

        // NOLINTNEXTLINE
        auto const &base = reinterpret_cast<clingo_base_t const &>(control->controller->base());
        Observer obs{base, *observer, data};
        prg.accept(obs, true);
    }
    CLINGO_CATCH;
}

extern "C" auto clingo_control_write_aspif(clingo_control_t *control, char const *path, size_t size,
                                           clingo_write_aspif_mode_t mode) -> bool {
    CLINGO_TRY {
        constexpr clingo_write_aspif_mode_t modes =
            clingo_write_aspif_mode_preamble | clingo_write_aspif_mode_preamble_auto | clingo_write_aspif_mode_append |
            clingo_write_aspif_mode_preprocess | clingo_write_aspif_mode_symbols;
        require(control != nullptr && valid_span(path, size) && (mode & ~modes) == 0);
        auto &prg = solver_program(control);
        if ((mode & clingo_write_aspif_mode_preprocess) != 0) {
            prg.endProgram();
        }
        auto file = CppClingo::Util::utf8_path({path, size});
        // NOTE: The buffer is always flushed after grounding. Hence, it will
        // always be empty if it is attached to an output stream in app mode.
        // In this scenario, it is better to explicitly set the preamble flag
        // to false to avoid writing the preamble multiple times.
        auto app = (mode & clingo_write_aspif_mode_append) != 0 &&
                   (size > 0 ? std::filesystem::exists(file) : !control->controller->buf().empty());
        auto pre = (mode & clingo_write_aspif_mode_preamble) != 0;
        if ((mode & clingo_write_aspif_mode_preamble_auto) != 0) {
            pre = !app;
        }
        auto output = [&](auto &out) {
            if ((mode & clingo_write_aspif_mode_symbols) != 0) {
                auto obs = ExtendedAspifWriter{control->sym_tab, control->controller->base(), out};
                prg.accept(obs, pre);
                if (!pre) {
                    obs.endStep();
                }
            } else {
                auto obs = Potassco::AspifOutput{out};
                prg.accept(obs, pre);
                // Clingo's aspif reader requires all programs to be zero terminated.
                // Thus, we call endStep here.
                if (!pre) {
                    obs.endStep();
                }
            }
        };
        if (size > 0) {
            auto out = std::ofstream{file, app ? std::ios::app : std::ios::out};
            out.exceptions(std::ios::failbit | std::ios::badbit);
            output(out);
        } else {
            auto &stream = control->controller->stream();
            output(stream);
            // NOTE: the text output might write to the buffer directly
            stream.commit();
        }
    }
    CLINGO_CATCH;
}

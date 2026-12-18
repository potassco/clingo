#pragma once

#include "lib.hh"

#include <clingo/control/controller.hh>
#include <clingo/control/fwd.hh>

#include <clingo/core/symbol.hh>

#include <clingo/util/algorithm.hh>
#include <clingo/util/unordered_map.hh>

#include <clingo/control.h>

#include <ostream>
#include <span>
#include <utility>
#include <vector>

namespace CppClingo::CAPI {

//! Helper to output symbols in extended aspif format.
//!
//! The table remembers which symbols have already been output.
class SymbolTable {
  public:
    //! Initialize the table before output.
    void init(CppClingo::Control::BaseView &view, std::ostream &out);
    //! Output ids of shown terms in extended aspif format.
    void begin_step();
    //! Output atoms in extended aspif format.
    void end_step();
    //! Get the underlying output stream.
    auto out() -> std::ostream & { return *out_; }

  private:
    struct State {
        State() = default;
        size_t atom : 1 = 0;
        size_t term : 1 = 0;
        size_t index : (8 * sizeof(size_t)) - 2 = 0;
    };

    auto output(CppClingo::Symbol const &sym) -> State &;

    CppClingo::Control::BaseView *view_ = nullptr;
    std::ostream *out_ = nullptr;
    size_t ids_ = 0;
    std::vector<size_t> buf_;
    CppClingo::Util::unordered_map<CppClingo::SharedSymbol, State> done_;
};

} // namespace CppClingo::CAPI

struct clingo_control {
    //! Construct a control object that is bound later.
    //!
    //! See bind().
    clingo_control(clingo_lib_t *lib, std::unique_ptr<CppClingo::Logger> log) : lib{lib}, log{std::move(log)} {
        assert(lib != nullptr && this->log != nullptr);
        clingo_lib_acquire(lib);
    }
    //! Construct a control that owns the given clasp and clingo objects.
    //!
    //! The controller has to use the given logger.
    clingo_control(clingo_lib_t *lib, std::unique_ptr<CppClingo::Logger> log,
                   std::unique_ptr<CppClingo::Control::Controller> controller, std::unique_ptr<Clasp::ClaspConfig> cfg,
                   std::unique_ptr<Clasp::ClaspFacade> clasp);
    clingo_control(clingo_control const &other) = delete;
    clingo_control(clingo_control &&other) noexcept = delete;
    auto operator=(clingo_control const &other) -> clingo_control & = delete;
    auto operator=(clingo_control &&other) noexcept -> clingo_control & = delete;
    //! Destroy the held clasp and clingo objects if the control is owning.
    ~clingo_control();
    //! Bind the control object to the clasp and clingo objects.
    //!
    //! The control will not own these objects and not delete them.
    void bind(CppClingo::Control::Controller *controller, Clasp::ClaspConfig *cfg, Clasp::ClaspFacade *clasp) {
        assert(!own);
        this->controller = controller;
        this->cfg = cfg;
        this->clasp = clasp;
        // NOTE: see the note in the owning constructor.
        this->controller->user_data() = this;
        own = false;
    }
    clingo_lib_t *lib;
    //! The logger of the control, which outlives the controller.
    std::unique_ptr<CppClingo::Logger> log;
    CppClingo::Control::Controller *controller = nullptr;
    Clasp::ClaspConfig *cfg = nullptr;
    Clasp::ClaspFacade *clasp = nullptr;
    std::vector<std::pair<clingo_finalizer_t, void *>> finalizers;
    CppClingo::CAPI::Owners owners;
    //! The symbol table used to write extended aspif.
    CppClingo::CAPI::SymbolTable sym_tab;
    std::atomic<size_t> ref_count = 1;
    bool own = false;
};

namespace CppClingo::CAPI {

inline auto convert(CppClingo::Input::ProgramParamVec const &parts) -> std::vector<clingo_part_t> {
    return CppClingo::Util::to_vec(parts, [](auto const &part) {
        return clingo_part_t{part.first->data(), part.first->size(), c_cast(part.second.data()), part.second.size()};
    });
}

inline auto convert(std::optional<CppClingo::Input::ProgramParamVec> const &parts) {
    if (parts) {
        return convert(*parts);
    }
    static constexpr clingo_part_t cpart = {"base", 4, nullptr, 0};
    return std::vector{cpart};
}

//! Convert the given parts checking the arguments on behalf of the calling function.
inline auto convert(clingo_control_t *control, clingo_part_t const *parts, size_t parts_size,
                    std::source_location loc = std::source_location::current()) -> CppClingo::Input::ProgramParamVec {
    require(valid_span(parts, parts_size), loc);
    for (auto const &part : std::span{parts, parts_size}) {
        require(valid_span(part.name, part.name_size) && valid_span(part.params, part.params_size), loc);
    }
    auto make_part = [&](auto const &sym) { return CppClingo::SharedSymbol{CppClingo::Symbol::from_rep(sym)}; };
    auto make_parts = [&](auto const &part) {
        return CppClingo::Input::ProgramParam{
            control->lib->store->string({part.name, part.name_size}),
            CppClingo::Util::to_vec(std::span{part.params, part.params_size}, make_part),
        };
    };
    return CppClingo::Util::to_vec(std::span{parts, parts_size}, make_parts);
}

} // namespace CppClingo::CAPI

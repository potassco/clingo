#pragma once

#include <clingo/control/controller.hh>
#include <clingo/control/grounder.hh>

#include <clingo/input/parser.hh>

#include <potassco/program_opts/errors.h>
#include <potassco/program_opts/program_options.h>
#include <potassco/program_opts/typed_value.h>

#include <charconv>
#include <cmath>
#include <utility>

namespace CppClingo::CAPI {

inline auto split(std::string_view const &source, char const *delimiter = " ") -> std::vector<std::string_view> {
    std::vector<std::string_view> results;
    size_t prev = 0;
    size_t next = 0;
    while ((next = source.find_first_of(delimiter, prev)) != std::string::npos) {
        if (next - prev != 0) {
            results.push_back(source.substr(prev, next - prev));
        }
        prev = next + 1;
    }
    if (prev < source.size()) {
        results.push_back(source.substr(prev));
    }
    return results;
}

//! The default minimum number of symbols created before an automatic garbage
//! collection.
constexpr size_t default_gc_minimum = 65536;

class ClingoOptions {
  public:
    ClingoOptions(Logger &log, SymbolStore &store) : log_{&log}, store_{&store}, parser_{log, store} {}

    void init(Potassco::ProgramOptions::OptionContext &root) {
        using namespace Potassco::ProgramOptions;
        auto parse_const = [this](std::string_view value) {
            // NOTE: this might use the logger.
            parser_.init(value, *store_->string("<const>"));
            auto def = parser_.parse_const_def();
            if (def) {
                const_defs_.emplace_back(*def);
            }
            return static_cast<bool>(def);
        };
        auto parse_parts = [&, this](std::string_view value) {
            // NOTE: this might use the logger.
            parser_.init(value, *store_->string("<parts>"));
            parts_ = parser_.parse_program_parts();
            return static_cast<bool>(parts_);
        };
        auto parse_imin = [this](std::string_view value) {
            return Potassco::stringTo(value, controller_opts_.imin) == std::errc{};
        };
        auto parse_imax = [this](std::string_view value) {
            if (Potassco::Parse::eqIgnoreCase(value, "none")) {
                controller_opts_.imax = std::nullopt;
                return true;
            }
            controller_opts_.imax = 0;
            return Potassco::stringTo(value, *controller_opts_.imax) == std::errc{};
        };
        auto parse_iquery = [this](std::string_view value) {
            bool is_id = false;
            for (auto c : value) {
                if ('a' <= c && c <= 'z') {
                    is_id = true;
                    continue;
                }
                if (c == '_' || c == '\'') {
                    continue;
                }
                if (is_id && (('A' <= c && c <= 'Z') || ('0' <= c && c <= '9'))) {
                    continue;
                }
                return false;
            }
            controller_opts_.iquery = value;
            return is_id;
        };
        auto parse_collect = [this](std::string_view value) {
            if (value == "no") {
                store_->gc_configure(0, 0);
                return true;
            }
            auto cfg = std::pair{0.0, default_gc_minimum};
            if (Potassco::stringTo(value, cfg) != std::errc{} || !(cfg.first >= 0) || std::isinf(cfg.first)) {
                return false;
            }
            store_->gc_configure(cfg.first, cfg.second);
            return true;
        };
        auto parse_level = [this](std::string_view value) {
            if (auto lvl = LogLevel::info; values<LogLevel>({
                    {"error", LogLevel::error},
                    {"warn", LogLevel::warn},
                    {"info", LogLevel::info},
                    {"debug", LogLevel::debug},
                    {"trace", LogLevel::trace},
                })(value, lvl)) {
                level_ = lvl;
                return true;
            }
            return false;
        };
        auto parse_limit = [this](std::string_view value) {
            // NOTE: unlike Potassco::stringTo, this rejects negative numbers
            auto limit = size_t{0};
            auto const *begin = value.data();
            auto const *end = value.data() + value.size(); // NOLINT
            if (auto [ptr, ec] = std::from_chars(begin, end, limit); ec == std::errc{} && ptr == end) {
                limit_ = limit;
                return true;
            }
            return false;
        };
        auto parse_info = [this](std::string_view value) {
            auto vals = values<std::pair<MessageCode, bool>>({
                {"all", std::pair{MessageCode::info, true}},
                {"none", std::pair{MessageCode::info, false}},
                {"operation-undefined", std::pair{MessageCode::info_operation_undefined, true}},
                {"atom-undefined", std::pair{MessageCode::info_atom_undefined, true}},
                {"file-included", std::pair{MessageCode::info_file_included, true}},
                {"global-variable", std::pair{MessageCode::info_global_variable, true}},
                {"no-operation-undefined", std::pair{MessageCode::info_operation_undefined, false}},
                {"no-atom-undefined", std::pair{MessageCode::info_atom_undefined, false}},
                {"no-file-included", std::pair{MessageCode::info_file_included, false}},
                {"no-global-variable", std::pair{MessageCode::info_global_variable, false}},
            });
            if (auto val = std::pair{MessageCode::info, true}; vals(value, val)) {
                if (val.first == MessageCode::info) {
                    for (auto const &[k, v] : vals.values) {
                        if (v.second == val.second && v.first != val.first) {
                            enable_.emplace_back(v);
                        }
                    }
                } else {
                    enable_.emplace_back(val);
                }
                return true;
            }
            return false;
        };
        auto parse_sigs = [this](std::string_view str) {
            for (auto &sig : split(str, ",")) {
                auto x = split(sig, "/");
                if (x.size() != 2) {
                    return false;
                }
                size_t arity = 0;
                const auto *begin = x[1].data();
                const auto *end = x[1].data() + x[1].size(); // NOLINT
                auto [ptr, ec] = std::from_chars(begin, end, arity);
                if (ec != std::errc{} || ptr != end) {
                    return false;
                }
                bool sign = !x[0].empty() && x[0][0] == '-';
                if (sign) {
                    x[0] = x[0].substr(1);
                }
                show_.emplace_back(store_->string(x[0]), arity, sign);
            }
            return true;
        };
        auto parse_profile = [this](std::string_view str) {
            auto ieq = [](std::string_view a, std::string_view b) {
                return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char ac, char bc) {
                           return std::tolower(static_cast<unsigned char>(ac)) ==
                                  std::tolower(static_cast<unsigned char>(bc));
                       });
            };

            controller_opts_.ropts.profile = Input::ProfileFlags::off;
            auto x = split(str, ",");
            if (x.empty() || x.size() >= 3) {
                return false;
            }
            if (ieq(x[0], "off")) {
                return x.size() == 1;
            }
            if (ieq(x[0], "detailed")) {
                controller_opts_.ropts.profile |= Input::ProfileFlags::detailed;
            } else if (ieq(x[0], "compact")) {
                controller_opts_.ropts.profile -= Input::ProfileFlags::detailed;
            } else {
                return false;
            }
            if (x.size() >= 2) {
                if (ieq(x[1], "step")) {
                    controller_opts_.ropts.profile |= Input::ProfileFlags::step;
                } else if (ieq(x[1], "accu")) {
                    controller_opts_.ropts.profile |= Input::ProfileFlags::accu;
                } else if (ieq(x[1], "both")) {
                    controller_opts_.ropts.profile |= Input::ProfileFlags::step;
                    controller_opts_.ropts.profile |= Input::ProfileFlags::accu;
                } else {
                    return false;
                }
            } else {
                controller_opts_.ropts.profile |= Input::ProfileFlags::accu;
            }
            return true;
        };
        auto parse_assign = [this](std::string_view str) {
            auto &assign = controller_opts_.gopts.assign;
            assign = AssignmentHeuristic{};
            auto x = split(str, ",");
            if (x.empty() || x.size() >= 3) {
                return false;
            }
            if (x[0] == "none") {
                assign.direction = AssignmentDirection::none;
                return x.size() == 1;
            }
            if (x[0] == "penalty") {
                assign.direction = AssignmentDirection::penalty;
            } else if (x[0] == "reward") {
                assign.direction = AssignmentDirection::reward;
            } else {
                return false;
            }
            assign.dynamic = x.size() >= 2 && x[1] == "dynamic";
            return x.size() == 1 || assign.dynamic || x[1] == "static";
        };
        auto parse_convert = [this](std::string_view str) {
            namespace Parse = Potassco::Parse;
            using namespace std::string_view_literals;

            if (auto key = "text"sv; Parse::eqIgnoreCase(str, key)) {
                ground_mode_ = true;
                return true;
            }

            static constexpr auto items = std::array{
                std::pair{Control::BackendType::aspif, "aspif"sv},
                std::pair{Control::BackendType::smodels, "smodels"sv},
                std::pair{Control::BackendType::reify, "reify"sv},
                std::pair{Control::BackendType::clasp, "no"sv},
            };
            // NOLINTNEXTLINE
            auto it = std::ranges::find_if(
                items, [&](auto const &kv) { return Parse::eqIgnoreCase(str, kv.second, kv.second.size()); });
            if (it == items.end()) {
                return false;
            }
            auto backend_type = it->first;
            str.remove_prefix(it->second.size());

            auto reify_flags = Control::ReifyFlags{};
            if (backend_type == Control::BackendType::reify) {
                while (Parse::matchOpt(str, ',')) {
                    if (auto key = "sccs"sv; Parse::eqIgnoreCase(str, key, key.size())) {
                        reify_flags |= Control::ReifyFlags::reify_scc;
                        str.remove_prefix(key.size());
                    } else if (key = "steps"sv; Parse::eqIgnoreCase(str, key, key.size())) {
                        reify_flags |= Control::ReifyFlags::reify_step;
                        str.remove_prefix(key.size());
                    } else {
                        return false;
                    }
                }
            }

            if (str.empty()) {
                controller_opts_.backend_type = backend_type;
                controller_opts_.reify_flags = reify_flags;
                return true;
            }
            return false;
        };

        root.addOptions("Grounder Options") //
            ("-c+,const", parse(parse_const).arg("<id>=<term>"),
             "Replace term occurrences of <id> with <term>")                                       //
            ("parts", parse(parse_parts).arg("<list>"), "Ground comma-separated program parts %A") //
            ("imin", parse(parse_imin).arg("<n>"), "Run incmode for at least %A steps")            //
            ("imax", parse(parse_imax).arg("<n>"),
             "Run incmode for at most %A steps [none]") //
            ("@2,iquery", parse(parse_iquery).arg("<id>"),
             "Use %A as query atom in incmode [query]") //
            ("istop",
             storeTo(controller_opts_.istop, values<Control::IStop>({
                                                 {"none", Control::IStop::none},
                                                 {"sat", Control::IStop::sat},
                                                 {"unsat", Control::IStop::unsat},
                                                 {"unknown", Control::IStop::unknown},
                                             })),
             "Stop incmode on {none|sat|unsat|unknown} [sat]") //
            ("@1,projection-mode",
             storeTo(controller_opts_.ropts.project_mode = Input::ProjectionMode::pure,
                     values<Input::ProjectionMode>({
                         {"none", Input::ProjectionMode::disabled},
                         {"anonymous", Input::ProjectionMode::anonymous},
                         {"pure", Input::ProjectionMode::pure},
                     })),
             "Project {none|anonymous|pure} variables [pure]") //
            ("@1,project-anonymous", flag(controller_opts_.ropts.project_anonymous = false),
             "Project anonymous variables in negative literals") //
            ("@1,estimate-function",
             storeTo(controller_opts_.gopts.fun = EstimateFunction::average, values<EstimateFunction>({
                                                                                 {"min", EstimateFunction::minimum},
                                                                                 {"max", EstimateFunction::maximum},
                                                                                 {"avg", EstimateFunction::average},
                                                                             })),
             "Combine domain estimates with {min|max|avg} [avg]") //
            ("@1,estimate-selector",
             storeTo(controller_opts_.gopts.sel = EstimateSelector::pred, values<EstimateSelector>({
                                                                              {"predicate", EstimateSelector::pred},
                                                                              {"all", EstimateSelector::all},
                                                                          })),
             "Use {predicate|all} literals in estimates [predicate]") //
            ("@1,assignment-heuristic", parse(parse_assign),
             "Order bodies taking assignments into account\n"
             "      %A: {none|penalty|reward}[,{static|dynamic}] [reward,dynamic]\n"
             "        penalty: Penalize binding the variables assignments compute\n"
             "        reward : Reward binding the variables assignments depend on\n"
             "        static : Ignore the variables bound by already selected literals\n"
             "        dynamic: Take the variables bound by already selected literals into account") //
            ("show", parse(parse_sigs).arg("<sigs>"),
             "Show comma-separated predicates %A") //
            ("profile", parse(parse_profile).implicit("detailed"),
             "Profile grounding\n"
             "      %A: {off|detailed|compact}[,<type>] (implicit: %I)\n"
             "        detailed: Print detailed profiling information\n"
             "        compact : Print compact profiling information\n"
             "        <type>  : Print profiles for {step|accu|both} [accu]\n"
             "          step  : Each grounding step\n"
             "          accu  : All grounding steps accumulated\n"
             "          both  : Both of the above");

        root.addOptions("Basic Options")                                                                          //
            ("single-shot", flag(controller_opts_.single_shot = false), "Force single shot solving")              //
            ("@1,log-level", parse(parse_level).arg("<level>"), "Set log level to {error|warn|info|debug|trace}") //
            ("@1,message-limit", parse(parse_limit).arg("<n>"),
             "Report at most <n> info messages and warnings (0 for no limit)") //
            ("@2,collect-symbols", parse(parse_collect).arg("<f>[,<m>]"),
             "Collect unused symbols automatically\n"
             "      %A: {no|<f>[,<m>]} [no]\n"
             "        <f>: Collect once the symbols created since the last collection\n"
             "             reach <f> times the symbols in the store after it\n"
             "        <m>: Create at least <m> symbols before collecting [65536]") //
            ("@1-W+,info", parse(parse_info),
             "Enable or disable info messages\n"
             "      %A: {all|none|[no-]<msg>}\n"
             "        atom-undefined     : Undefined atom as in a :- b.\n"
             "        file-included      : File included more than once\n"
             "        operation-undefined: Undefined operation as in p(1/0).\n"
             "        global-variable    : Global variable in aggregate") //
            ("convert", parse(parse_convert),
             "Print converted program and exit\n"
             "      %A: {no|text|aspif|smodels|reify}[,<opts>]\n"
             "        no     : Do not convert the program\n"
             "        text   : Print ground program in text format\n"
             "        aspif  : Print program in ASP intermediate format\n"
             "        smodels: Print program in smodels format\n"
             "        reify  : Print program as reified facts with <opts>\n"
             "          sccs : Compute and print SCCs\n"
             "          steps: Add step numbers");
    }

    void apply(Control::Controller &controller) {
        for (auto const &[name, value] : const_defs_) {
            controller.add_const(*name, *value);
        }
        for (auto const &sig : show_) {
            controller.grounder().show(sig);
        }
        if (parts_) {
            controller.grounder().set_parts(*parts_);
        } else {
            controller.grounder().set_parts(std::nullopt);
        }
    }

    //! Configure the logger once the options have been parsed successfully.
    //!
    //! The logger might be shared, so it is left untouched if parsing fails.
    void apply_logger() {
        if (level_) {
            log_->set_level(*level_);
        }
        if (limit_) {
            log_->set_limit(*limit_);
        }
        for (auto const &[code, enable] : enable_) {
            log_->enable(code, enable);
        }
        level_.reset();
        limit_.reset();
        enable_.clear();
    }

    auto init_app_mode(std::string_view str) -> bool {
        namespace Parse = Potassco::Parse;
        using namespace std::string_view_literals;

        static constexpr auto items = std::array{
            std::pair{Control::AppMode::parse, "parse"sv},
            std::pair{Control::AppMode::rewrite, "rewrite"sv},
            std::pair{Control::AppMode::solve, "default"sv},
        };
        // NOLINTNEXTLINE
        auto it = std::ranges::find_if(items, [&](auto const &kv) { return Parse::eqIgnoreCase(str, kv.second); });
        if (it == items.end()) {
            return false;
        }
        controller_opts_.mode = it->first;
        return true;
    }

    void validate_options([[maybe_unused]] Potassco::ProgramOptions::ParsedOptions const &parsed) {
        if ((mode() != Control::AppMode::solve && ground_mode_) ||
            (backend_type() != Control::BackendType::clasp && mode() != Control::AppMode::solve)) {
            throw Potassco::ProgramOptions::Error("incompatible values for options '--convert' and '--mode'");
        }
        if (std::exchange(ground_mode_, false)) {
            assert(backend_type() == Control::BackendType::clasp);
            mode() = Control::AppMode::ground;
        }
    }

    auto mode() -> Control::AppMode & { return controller_opts_.mode; }
    auto backend_type() -> Control::BackendType & { return controller_opts_.backend_type; }

    auto controller_options() -> Control::ControllerOptions const & { return controller_opts_; }

  private:
    Logger *log_;
    SymbolStore *store_;
    Input::Parser parser_;
    Control::ControllerOptions controller_opts_;
    std::vector<CppClingo::Input::SharedSig> show_;
    std::optional<Input::ProgramParamVec> parts_;
    std::vector<std::pair<SharedString, SharedSymbol>> const_defs_;
    std::optional<LogLevel> level_;
    std::optional<size_t> limit_;
    std::vector<std::pair<MessageCode, bool>> enable_;
    bool ground_mode_ = false;
};

} // namespace CppClingo::CAPI

#pragma once

#include <clingo/solve.hh>

#include <functional>
#include <memory>
#include <string_view>

namespace Clingo::Test {

//! Logger forwarding messages to callbacks.
class FunctionLogger : public Logger {
  public:
    //! Callback to report messages.
    using Log = std::function<void(MessageCode, std::string_view)>;
    //! Callback to decide whether to report messages.
    using Check = std::function<bool(MessageCode)>;

    explicit FunctionLogger(Log log, Check check = nullptr) : log_{std::move(log)}, check_{std::move(check)} {}

    //! Create a logger that can be passed to objects.
    static auto make(Log log, Check check = nullptr) -> std::unique_ptr<Logger> {
        return std::make_unique<FunctionLogger>(std::move(log), std::move(check));
    }

    void log(MessageCode code, std::string_view message) override { log_(code, message); }
    auto check(MessageCode code) -> bool override { return check_ == nullptr || check_(code); }

  private:
    Log log_;
    Check check_;
};

using MV = std::vector<std::vector<std::string>>;

class MCB : public SolveEventHandler {
  public:
    explicit MCB(MV &models) : models_{&models} { models_->clear(); }

    using SolveEventHandler::model;

    auto model(ConstModel model) -> bool {
        if (!proven && model.optimality_proven()) {
            models_->clear();
            proven = true;
        }
        models_->emplace_back();
        for (auto &sym : model.symbols(Clingo::ShowFlags::shown)) {
            models_->back().push_back(sym.to_string());
        }
        std::ranges::sort(models_->back());
        return true;
    }

  private:
    auto do_model(Model model) -> bool override { return MCB::model(static_cast<ConstModel>(model)); }
    auto do_finish([[maybe_unused]] SolveResult result) noexcept -> void override { std::ranges::sort(*models_); }
    MV *models_;
    bool proven = false;
};

} // namespace Clingo::Test

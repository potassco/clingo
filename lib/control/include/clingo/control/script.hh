#pragma once

#include <clingo/ground/script.hh>

#include <clingo/core/location.hh>
#include <clingo/core/logger.hh>
#include <clingo/core/symbol.hh>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace CppClingo::Control {

//! @addtogroup control
//! @{

class Solver;

//! Script providing code execution, main, and callbacks.
//!
//! This interface should be implemented by custom scripts.
class Script : public Ground::ScriptCallback {
  public:
    //! Run the main function.
    void main(Solver &slv) { do_main(slv); }
    //! Execute the given code.
    void exec(std::string_view code) { do_exec(code); }
    //! Get the script version.
    [[nodiscard]] auto version() -> std::string_view { return do_version(); }

  private:
    virtual void do_exec(std::string_view code) = 0;
    virtual void do_main(Solver &slv) = 0;
    [[nodiscard]] virtual auto do_version() -> std::string_view = 0;
};
//! A unique pointer to a script.
using UScript = std::unique_ptr<Script>;

//! Helper to run specific code and callbacks.
//!
//! Named scripts can be registered. Code, main, and callback execution and is
//! dispatched to registered scripts.
class Scripts : public Ground::ScriptCallback, public Ground::ScriptExec {
  public:
    //! Register the given script.
    void register_script(std::string_view name, UScript script);
    //! Run the main function.
    void main(Solver &slv);
    //! Get the version of the registered scripts.
    auto extend_version(std::string &str, bool leading_comma = false) -> size_t {
        size_t count = 0;
        for (auto const &[name, script] : scripts_) {
            if (leading_comma) {
                str.append(", ");
            } else {
                leading_comma = true;
            }
            str.append(name).append(" version ").append(script->version());
            ++count;
        }
        return count;
    }

  private:
    void do_exec(Location const &loc, Logger &log, std::string_view name, std::string_view code) override;
    auto do_callable(std::string_view name, size_t args) -> bool override;
    void do_call(Location const &loc, std::string_view name, SymbolSpan args, SymbolVec &out) override;

    std::vector<std::pair<std::string, UScript>> scripts_;
};

//! @}

} // namespace CppClingo::Control

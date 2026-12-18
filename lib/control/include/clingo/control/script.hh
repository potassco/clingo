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

class Controller;

//! Script providing code execution, main, and callbacks.
//!
//! This interface should be implemented by custom scripts.
class Script : public Ground::ScriptCallback {
  public:
    //! Run the main function.
    void main(Controller &controller) { do_main(controller); }
    //! Execute the given code.
    void exec(std::string_view code) { do_exec(code); }
    //! Get the script version.
    [[nodiscard]] auto version() -> std::string_view { return do_version(); }

  private:
    virtual void do_exec(std::string_view code) = 0;
    virtual void do_main(Controller &controller) = 0;
    [[nodiscard]] virtual auto do_version() -> std::string_view = 0;
};
//! A unique pointer to a script.
using UScript = std::unique_ptr<Script>;

//! Helper to run specific code and callbacks.
//!
//! Named scripts can be registered. Code, main, and callback execution is
//! dispatched to registered scripts. Script names must be unique and at most
//! one script may define a function; otherwise, errors are raised.
//! Functions can be overridden via the context passed when grounding.
class Scripts : public Ground::ScriptCallback, public Ground::ScriptExec {
  public:
    //! Register the given script.
    //!
    //! Throws std::invalid_argument if a script with the same name exists.
    void register_script(std::string_view name, UScript script);
    //! Run the main function.
    void main(Controller &controller);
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
    //! Find the script defining the given function.
    //!
    //! Throws if more than one script defines it.
    auto find_(std::string_view name, size_t args) -> Script *;

    using ScriptVec = std::vector<std::pair<std::string, UScript>>;
    ScriptVec scripts_;
};

//! @}

} // namespace CppClingo::Control

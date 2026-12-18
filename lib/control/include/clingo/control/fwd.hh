#pragma once

// NOTE: forward declarations to refer to types without including the
// headers defining them, which are expensive to parse; clasp/claspfwd.h
// does not declare the facade and configuration types used here

namespace Clasp {

class ClaspConfig;
class ClaspFacade;
struct Model;

} // namespace Clasp

namespace Clasp::Asp {

class LogicProgram;

} // namespace Clasp::Asp

namespace Clasp::Cli {

class ClaspCliConfig;

} // namespace Clasp::Cli

namespace CppClingo::Control {

class BaseView;
class Grounder;

} // namespace CppClingo::Control

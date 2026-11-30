#pragma once

// NOTE: forward declarations to refer to types without including the
// headers defining them, which are expensive to parse; this includes clasp
// types missing in clasp/claspfwd.h

namespace Clasp {

class ClaspConfig;
class ClaspFacade;

} // namespace Clasp

namespace Clasp::Cli {

class ClaspCliConfig;

} // namespace Clasp::Cli

namespace CppClingo::Control {

class BaseView;
class Grounder;

} // namespace CppClingo::Control

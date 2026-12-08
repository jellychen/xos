/**
 * @file interpreter-binding.cc
 * @brief Installs the built-in console and performance bindings at startup.
 */

#include "interpreter-binding.h"
#include "performance/performance.h"

#include <components/interpreter/runtime.h>

#include <stdexcept>
#include <utility>

namespace XOS::InterpreterBinding {

/**
 * @brief Check startup globals before publishing the built-in extensions.
 * @param interpreter Target context on the current thread.
 * @param consoleSink Optional output callback moved into the console extension.
 * @throws std::runtime_error If a startup global is reserved or a binding cannot be installed.
 */
void InstallAll(Interpreter::Interpreter& interpreter, Console::Sink consoleSink) {
    // Check the second binding before installing the console. The console installer checks its
    // own global before publishing any methods.
    if (Interpreter::Detail::Runtime::ShareFrom(interpreter)->HasOwnGlobal("performance")) {
        throw std::runtime_error("performance global is already installed or reserved");
    }
    Console::Install(interpreter, std::move(consoleSink));
    Performance::Install(interpreter);
}

}  // namespace XOS::InterpreterBinding

/**
 * @file interpreter-binding.cc
 * @brief Installs the built-in console and performance bindings at startup.
 */

#include "interpreter-binding.h"
#include "performance/performance.h"

#include "../interpreter/interpreter.h"

#include <stdexcept>
#include <utility>

namespace XOS::InterpreterBinding {

/**
 * @brief Check startup globals before publishing the built-in extensions.
 * @param interpreter Target context on the current thread.
 * @param consoleSink Optional output callback moved into the console extension.
 * @return SUPPORTED once all extensions have been installed.
 * @throws std::runtime_error If a startup global is reserved or a binding cannot be installed.
 */
SystemSupport InstallAll(Interpreter::Interpreter& interpreter, Console::Sink consoleSink) {
    /*
     * Check the clock first so a name conflict leaves the original console untouched.
     */
    if (interpreter.HasOwnGlobal("performance")) {
        throw std::runtime_error("performance global is already installed or reserved");
    }
    Console::Install(interpreter, std::move(consoleSink));
    return Performance::Install(interpreter);
}

}  // namespace XOS::InterpreterBinding

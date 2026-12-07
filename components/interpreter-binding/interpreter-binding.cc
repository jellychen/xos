/**
 * @file interpreter-binding.cc
 * @brief Installs the built-in console and performance bindings at startup.
 */

#include "interpreter-binding.h"
#include "performance/performance.h"

#include <components/interpreter/interpreter.h>

#include <utility>

namespace XOS::InterpreterBinding {

/**
 * @brief Check startup globals before publishing the built-in extensions.
 * @param interpreter Target context on the current thread.
 * @param consoleSink Optional output callback moved into the console extension.
 * @throws std::runtime_error If a startup global is reserved or a binding cannot be installed.
 */
void InstallAll(Interpreter::Interpreter& interpreter, Console::Sink consoleSink) {
    // Reject startup conflicts before either installer publishes its global.
    interpreter.Run(
        R"js(
            if (Object.hasOwn(globalThis, 'performance')) {
                throw new Error('performance global is already installed or reserved');
            }
            if (Object.getOwnPropertyDescriptor(globalThis, 'console')?.configurable === false) {
                throw new Error('console global is already installed or reserved');
            }
        )js",
        "interpreter-binding");
    Console::Install(interpreter, std::move(consoleSink));
    Performance::Install(interpreter);
}

}  // namespace XOS::InterpreterBinding

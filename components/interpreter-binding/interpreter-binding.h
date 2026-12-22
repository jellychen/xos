/**
 * @file interpreter-binding.h
 * @brief Registers the built-in interpreter extensions through one startup entry point.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_INTERPRETER_BINDING_H
#define COMPONENTS_INTERPRETER_BINDING_INTERPRETER_BINDING_H

#include "console/console.h"
#include "performance/performance.h"
#include "system-support.h"

namespace XOS::InterpreterBinding {

/**
 * @brief Install all built-in extensions in one JavaScript context.
 * @param interpreter Context on its owning thread before scripts or extensions have been loaded.
 * @param consoleSink Optional output callback transferred to the console extension.
 * @return SUPPORTED after installation, or UNSUPPORTED when built without an engine.
 * @throws std::runtime_error If an extension's global is already reserved or installation fails.
 */
SystemSupport InstallAll(Interpreter::Interpreter& interpreter, Console::Sink consoleSink = {});

}  // namespace XOS::InterpreterBinding

#endif  // COMPONENTS_INTERPRETER_BINDING_INTERPRETER_BINDING_H

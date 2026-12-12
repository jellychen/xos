/**
 * @file console.h
 * @brief Routes JavaScript console output to the host application.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_CONSOLE_CONSOLE_H
#define COMPONENTS_INTERPRETER_BINDING_CONSOLE_CONSOLE_H

#include "../system-support.h"

#include <functional>
#include <string_view>

namespace XOS::Interpreter {

class Interpreter;

}  // namespace XOS::Interpreter

namespace XOS::InterpreterBinding::Console {

/**
 * @brief Receives a console method name and its UTF-8 message on the interpreter's thread.
 * @details The views are borrowed for the duration of the callback.
 */
using Sink = std::function<void(std::string_view level, std::string_view message)>;

/**
 * @brief Attach host output to console.debug, log, info, warn and error.
 * @param interpreter Target context, used on its owning thread before running application scripts.
 * @param sink Callback transferred to the context. An empty sink uses stdout and stderr.
 * @return SUPPORTED after installation, or UNSUPPORTED when built without an engine.
 * @throws std::runtime_error If the console cannot be installed or is already installed.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter, Sink sink = {});

}  // namespace XOS::InterpreterBinding::Console

#endif  // COMPONENTS_INTERPRETER_BINDING_CONSOLE_CONSOLE_H

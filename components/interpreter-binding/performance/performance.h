/**
 * @file performance.h
 * @brief Exposes a monotonic clock to JavaScript.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H
#define COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H

#include "../system-support.h"

namespace XOS::Interpreter {

class Interpreter;

}  // namespace XOS::Interpreter

namespace XOS::InterpreterBinding::Performance {

/**
 * @brief Install performance.now() and performance.timeOrigin in one JavaScript context.
 * @param interpreter Target context, used on its owning thread before running application scripts.
 * @return SUPPORTED after installation, or UNSUPPORTED when built without an engine.
 * @details now() reports monotonic milliseconds since installation. timeOrigin reports the
 *          installation time in milliseconds since the Unix epoch.
 * @throws std::invalid_argument If the context already has an own performance property.
 * @throws std::runtime_error If the runtime cannot publish the binding.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter);

}  // namespace XOS::InterpreterBinding::Performance

#endif  // COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H

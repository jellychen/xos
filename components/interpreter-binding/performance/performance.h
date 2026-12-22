/**
 * @file performance.h
 * @brief Exposes a monotonic clock and user timing records to JavaScript.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H
#define COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H

#include "../system-support.h"

namespace XOS::Interpreter {

class Interpreter;

}  // namespace XOS::Interpreter

namespace XOS::InterpreterBinding::Performance {

/**
 * @brief Install the performance clock and a private timeline in one JavaScript context.
 * @param interpreter Target context, used on its owning thread before running application scripts.
 * @return SUPPORTED after installation, or UNSUPPORTED when built without an engine.
 * @details now() reports monotonic milliseconds since installation. timeOrigin reports the
 *          installation time in milliseconds since the Unix epoch. mark() and measure()
 *          record snapshots until clearMarks(), clearMeasures() or context shutdown.
 *          getEntries(), getEntriesByName() and getEntriesByType() order results by start time.
 * @throws std::invalid_argument If the context already has an own performance property.
 * @throws std::runtime_error If the runtime cannot publish the binding.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter);

}  // namespace XOS::InterpreterBinding::Performance

#endif  // COMPONENTS_INTERPRETER_BINDING_PERFORMANCE_PERFORMANCE_H

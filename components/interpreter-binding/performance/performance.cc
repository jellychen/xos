/**
 * @file performance.cc
 * @brief Registers a per-context performance clock through the public binding API.
 */

#include "performance.h"

#include "../../interpreter/interpreter.h"

#include <chrono>

namespace XOS::InterpreterBinding::Performance {

/**
 * @brief Sample a context-local origin and publish the corresponding clock.
 * @param interpreter Target context on the current thread.
 * @return SUPPORTED once the clock is published.
 * @throws std::invalid_argument If the performance global already exists.
 * @throws std::runtime_error If the runtime cannot publish the binding.
 */
SystemSupport Install(Interpreter::Interpreter& interpreter) {
    using Milliseconds = std::chrono::duration<double, std::milli>;

    /**
     * @brief Pair the monotonic starting point with its Unix epoch timestamp in milliseconds.
     */
    const auto   start = std::chrono::steady_clock::now();
    const double timeOrigin =
        Milliseconds(std::chrono::system_clock::now().time_since_epoch()).count();

    /**
     * @brief Elapsed milliseconds independent of wall clock adjustments.
     */
    const auto now = [start] {
        return Milliseconds(std::chrono::steady_clock::now() - start).count();
    };
    interpreter.Bind(
        "performance",
        {
            {"timeOrigin", timeOrigin},
            {       "now",        now}
    });
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::InterpreterBinding::Performance

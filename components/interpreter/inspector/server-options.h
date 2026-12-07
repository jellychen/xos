/**
 * @file server-options.h
 * @brief Configures the interpreter's optional Chrome DevTools endpoint.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_SERVER_OPTIONS_H
#define COMPONENTS_INTERPRETER_INSPECTOR_SERVER_OPTIONS_H

#include <chrono>
#include <cstdint>

namespace XOS::Interpreter::Inspector {

/**
 * @brief Controls debugger startup and the maximum duration of a pause.
 */
struct ServerOptions {
    /** @brief IPv4 loopback port. Zero asks the operating system to select a port. */
    std::uint16_t port_ = 9229;

    /**
     * @brief Maximum wait for DevTools before the first script or function call.
     * @details Zero leaves startup nonblocking. A positive value pauses the first statement
     *          if DevTools attaches before the deadline.
     */
    std::chrono::milliseconds break_on_start_timeout_{0};

    /** @brief Maximum duration of an individual debugger pause. */
    std::chrono::milliseconds pause_timeout_ = std::chrono::seconds(60);
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_SERVER_OPTIONS_H

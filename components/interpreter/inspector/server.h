/**
 * @file server.h
 * @brief Exposes an interpreter to a local Chrome DevTools client.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_SERVER_H
#define COMPONENTS_INTERPRETER_INSPECTOR_SERVER_H

#include "system-support.h"
#include "server-options.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace XOS::Interpreter {

class Interpreter;

namespace Inspector {

class Session;
class Transport;

/**
 * @brief Runs an optional loopback inspector endpoint for one interpreter.
 * @details Create, use and destroy the server on the interpreter's thread, with a single
 *          DevTools client at a time. The server retains the interpreter runtime until it closes.
 *          Script execution and JavaScript calls automatically dispatch pending messages.
 */
class Server final {
public:

    /**
     * @brief Start HTTP discovery and the Chrome DevTools WebSocket endpoint.
     * @param interpreter Interpreter to debug on the current thread.
     * @param port IPv4 loopback port. Use zero to select an available port.
     * @param pauseTimeout Maximum time a single pause can last.
     * @throws std::runtime_error If the server cannot listen or attach.
     */
    explicit Server(
        Interpreter&              interpreter,
        std::uint16_t             port         = 9229,
        std::chrono::milliseconds pauseTimeout = std::chrono::seconds(60));

    /**
     * @brief Start a local endpoint with explicit startup and pause settings.
     * @param interpreter Interpreter to debug on the current thread.
     * @param options Endpoint and pause settings copied during startup.
     */
    Server(Interpreter& interpreter, const ServerOptions& options);

    /**
     * @brief Detach the debugger session and close the local endpoint.
     * @pre Destroy the server outside script execution and debugger polling.
     */
    ~Server();

    /**
     * @brief Return the actual loopback port.
     * @return TCP port used for HTTP discovery and the WebSocket endpoint.
     */
    [[nodiscard]] std::uint16_t GetPort() const noexcept;

    /**
     * @brief Return the session URL for a Chrome DevTools client.
     * @return WebSocket URL on the IPv4 loopback address.
     */
    [[nodiscard]] std::string GetWebSocketUrl() const;

    /**
     * @brief Process queued protocol messages while the host is between scripts.
     */
    void Poll();

    /**
     * @brief Process incoming messages until DevTools completes its initial attach.
     * @param timeout Maximum time to wait on the interpreter's thread.
     * @return True after DevTools sends Runtime.runIfWaitingForDebugger.
     */
    [[nodiscard]] bool WaitForDebugger(
        std::chrono::milliseconds timeout = std::chrono::seconds(60));

    /**
     * @brief Pause at the first statement of the next script so DevTools can step through it.
     * @throws std::runtime_error If no debugger has attached.
     */
    void BreakOnNextStatement();

private:

    /**
     * @brief HTTP discovery and WebSocket transport on the loopback interface.
     */
    std::unique_ptr<Transport> transport_;

    /**
     * @brief Debugger session destroyed before its transport.
     */
    std::unique_ptr<Session> session_;
};

}  // namespace Inspector
}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_SERVER_H

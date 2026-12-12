/**
 * @file server.cc
 * @brief Provides the optional local DevTools server API.
 */

#include "server.h"

#include "../runtime.h"
#if XOS_INTERPRETER_HAS_QUICKJS
#include "quickjs-session.h"
#else
#include "session.h"
#endif
#include "transport.h"

namespace XOS::Interpreter::Inspector {

/**
 * @brief Start the optional local inspector endpoint.
 * @param interpreter Interpreter whose context will be inspected.
 * @param port TCP port, or zero to select an available one.
 * @param pauseTimeout Maximum time a single pause can last.
 */
Server::Server(Interpreter& interpreter, std::uint16_t port, std::chrono::milliseconds pauseTimeout)
    : Server(interpreter, ServerOptions{.port_ = port, .pause_timeout_ = pauseTimeout}) {
}

/**
 * @brief Start the transport and register the debugger with the interpreter.
 * @param interpreter Interpreter whose context will be inspected.
 * @param options Endpoint and pause settings copied during startup.
 */
Server::Server(Interpreter& interpreter, const ServerOptions& options)
    : transport_(std::make_unique<Transport>(options.port_)),
      session_(
          std::make_unique<Session>(
              Detail::Runtime::ShareFrom(interpreter),
              *transport_,
              options)) {
}

/**
 * @brief Destroy the session before closing its transport.
 */
Server::~Server() = default;

/**
 * @brief Return the active inspection port.
 * @return Local TCP port.
 */
std::uint16_t Server::GetPort() const noexcept {
    return transport_->GetPort();
}

/**
 * @brief Return the connection URL for this debugging target.
 * @return Full WebSocket URL.
 */
std::string Server::GetWebSocketUrl() const {
    return transport_->GetWebSocketUrl();
}

/**
 * @brief Process any queued protocol commands without waiting for new traffic.
 */
void Server::Poll() {
    session_->Poll();
}

/**
 * @brief Wait for Chrome DevTools to complete the attach sequence.
 * @param timeout Maximum blocking interval.
 * @return True when the startup gate has been released.
 */
bool Server::WaitForDebugger(std::chrono::milliseconds timeout) {
    return session_->WaitForDebugger(timeout);
}

/**
 * @brief Schedule debugger entry at the first statement of the next script.
 */
void Server::BreakOnNextStatement() {
    session_->BreakOnNextStatement();
}

}  // namespace XOS::Interpreter::Inspector

/**
 * @file session.h
 * @brief Connects the local inspector transport to a V8 context.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_SESSION_H
#define COMPONENTS_INTERPRETER_INSPECTOR_SESSION_H

#include "server-options.h"

#include <v8.h>
#if __has_include(<v8-inspector.h>)
#include <v8-inspector.h>
#else
#error "Configure --interpreter_inspector_headers with v8-inspector.h from the matching V8 SDK."
#endif

#include <chrono>
#include <cstdint>
#include <memory>

namespace XOS::Interpreter::Detail {

class Runtime;

}  // namespace XOS::Interpreter::Detail

namespace XOS::Interpreter::Inspector {

class Transport;

/**
 * @brief Owns the V8 Inspector and a single DevTools session on the interpreter thread.
 */
class Session final : private v8_inspector::V8InspectorClient,
                      private v8_inspector::V8Inspector::Channel {
public:

    /**
     * @brief Register the interpreter context with V8 Inspector.
     * @param runtime Runtime retained while the debugger is attached.
     * @param transport Network transport borrowed for this session's lifetime.
     * @param options Startup and pause settings copied during attachment.
     */
    Session(
        const std::shared_ptr<Detail::Runtime>& runtime,
        Transport&                              transport,
        const ServerOptions&                    options);

    /**
     * @brief Unregister the context before releasing the inspector and runtime.
     */
    ~Session() override;

    /**
     * @brief Dispatch currently queued protocol messages.
     */
    void Poll();

    /**
     * @brief Wait for the client to release the startup gate.
     * @param timeout Maximum time to wait for the debugger handshake.
     * @return True if the client completed attachment.
     */
    [[nodiscard]] bool WaitForDebugger(std::chrono::milliseconds timeout);

    /**
     * @brief Ask the active debugger to pause at the next statement.
     */
    void BreakOnNextStatement();

private:

    /**
     * @brief Service DevTools before the interpreter runs user code.
     */
    void BeforeExecution();

    /**
     * @brief Schedule a pause in the current connected debugger session.
     * @pre A protocol session is active.
     */
    void SchedulePause();

    /**
     * @brief Update the active V8 session and process waiting commands.
     */
    void Dispatch();

    /**
     * @brief Process protocol messages until the debugger resumes execution.
     * @param contextGroupId V8's context group identifier.
     */
    void runMessageLoopOnPause(int contextGroupId) override;

    /**
     * @brief Stop waiting after a debugger continue or step command.
     */
    void quitMessageLoopOnPause() override;

    /**
     * @brief Record that the startup gate has been released by DevTools.
     * @param contextGroupId V8's context group identifier.
     */
    void runIfWaitingForDebugger(int contextGroupId) override;

    /**
     * @brief Find the interpreter's persistent context for debugger evaluations.
     * @param contextGroupId V8's context group identifier.
     * @return Local context for the requested group or empty for another group.
     */
    v8::Local<v8::Context> ensureDefaultContextInGroup(int contextGroupId) override;

    /**
     * @brief Forward a command response over the WebSocket transport.
     * @param callId Protocol command identifier already present in the outgoing message.
     * @param message Owned Inspector protocol message.
     */
    void sendResponse(int callId, std::unique_ptr<v8_inspector::StringBuffer> message) override;

    /**
     * @brief Forward a V8 event over the WebSocket transport.
     * @param message Owned Inspector notification.
     */
    void sendNotification(std::unique_ptr<v8_inspector::StringBuffer> message) override;

    /**
     * @brief Fulfill the Inspector channel callback after synchronous writes.
     */
    void flushProtocolNotifications() override;

    /**
     * @brief Write a string in Inspector's UTF-8 WebSocket format.
     * @param message View borrowed from a V8 Inspector string buffer.
     */
    void Send(v8_inspector::StringView message);

    /** @brief Runtime kept alive until all debugger handles have been released. */
    std::shared_ptr<Detail::Runtime> runtime_;

    /** @brief Keeps V8 thread-local debug state on the owning thread across host calls. */
    v8::Locker lock_;

    /** @brief Local network transport, owned by the enclosing server. */
    Transport& transport_;

    /** @brief Maximum time to keep the interpreter paused at a single breakpoint. */
    std::chrono::milliseconds pause_timeout_;

    /** @brief Optional wait for the first user script or function call. */
    std::chrono::milliseconds break_on_start_timeout_;

    /** @brief V8 inspector registered for this isolate. */
    std::unique_ptr<v8_inspector::V8Inspector> inspector_;

    /** @brief Protocol session bound to the current WebSocket generation. */
    std::unique_ptr<v8_inspector::V8InspectorSession> session_;

    /** @brief Generation of the client associated with the current V8 session. */
    std::uint64_t client_ = 0;

    /** @brief True after the connected client sends the startup release command. */
    bool debugger_ready_ = false;

    /** @brief True while V8 is waiting in the nested debugger loop. */
    bool paused_ = false;

    /** @brief Prevents nested interpreter calls from dispatching inside an Inspector command. */
    bool dispatching_ = false;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_SESSION_H

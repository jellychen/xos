/**
 * @file quickjs-session.h
 * @brief Chrome DevTools session for the instrumented QuickJS runtime.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SESSION_H
#define COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SESSION_H

#include "../quickjs/debugger.h"
#include "../quickjs/runtime.h"
#include "quickjs-position.h"
#include "quickjs-script.h"
#include "quickjs-breakpoint.h"
#include "quickjs-remote.h"
#include "server-options.h"

#include <chrono>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace XOS::Interpreter::Inspector {

class Transport;

/**
 * @brief Runs protocol commands and all QuickJS handle operations on the interpreter thread.
 */
class Session final {
public:

    /**
     * @brief Install callbacks only for the context that owns the server.
     * @param runtime Context retained until detach.
     * @param transport Borrowed server transport.
     * @param options Startup and pause settings copied by the session.
     * @throws std::invalid_argument For invalid timeouts.
     * @throws std::runtime_error If a session is active or the heap is executing.
     */
    Session(
        const std::shared_ptr<Detail::Runtime>& runtime,
        Transport&                              transport,
        const ServerOptions&                    options);

    /**
     * @brief Stop callbacks before any captured handles are destroyed.
     */
    ~Session();

    /**
     * @brief Reset all client-owned state on a reconnect and dispatch a bounded batch.
     */
    void Poll();

    /**
     * @brief Wait for a complete client handshake, using one deadline across reconnects.
     * @param timeout Maximum wait in milliseconds.
     * @return True after the client releases the startup gate.
     */
    [[nodiscard]] bool WaitForDebugger(std::chrono::milliseconds timeout);

    /**
     * @brief Schedule an unconditional pause at the next statement.
     * @throws std::runtime_error If the debugger is disabled.
     */
    void BreakOnNextStatement();

private:

    /**
     * @brief Local aliases for protocol records and the monotonic timeout clock.
     */
    using Position   = QuickJsPosition;
    using Script     = QuickJsScript;
    using Breakpoint = QuickJsBreakpoint;
    using Remote     = QuickJsRemote;
    using Clock      = std::chrono::steady_clock;

    /**
     * @brief Consume the optional startup gate once, before running application code.
     */
    void BeforeExecution();

    /**
     * @brief Save only a bounded set of recent sources, including nested function locations.
     * @param id Script ID.
     * @param url Diagnostic file name.
     * @param source UTF-8 text borrowed for copying.
     * @param function Compiled body borrowed for statement enumeration.
     */
    void
    Parsed(std::uint32_t id, std::string_view url, std::string_view source, JSValueConst function);

    /**
     * @brief Publish source metadata and bind any matching pending URL breakpoints.
     * @param script Retained source and executable locations.
     */
    void Announce(const Script& script);

    /**
     * @brief Test step depth and breakpoints only at actual statement boundaries.
     * @param id Executing script ID.
     * @param position Zero-based location.
     * @param forced Whether a debugger statement requested a pause.
     */
    void Statement(std::uint32_t id, Position position, bool forced);

    /**
     * @brief Pump commands on the owning thread until resume, disconnect or timeout.
     * @param hits Borrowed JSON array of matching breakpoint IDs.
     */
    void Pause(const std::string& hits);

    /**
     * @brief Process one command, translating driver errors into CDP errors.
     * @param text Borrowed JSON command from the active client.
     */
    void Dispatch(std::string_view text);

    /**
     * @brief Handle execution control, source lookup and remote object commands.
     * @param method Protocol method name.
     * @param params Decoded command arguments.
     * @return Serialized command result.
     * @throws std::invalid_argument For unsupported commands or invalid arguments.
     */
    [[nodiscard]] std::string Command(std::string_view method, const Value& params);

    /**
     * @brief Send a CDP event through the existing asynchronous writer.
     * @param method Event name.
     * @param params Serialized parameter object.
     */
    void Notify(std::string_view method, const std::string& params);

    /**
     * @brief Look up a retained script from this session's history.
     * @param id Script identifier.
     * @return Record borrowed until eviction.
     * @throws std::invalid_argument If the source is unavailable.
     */
    [[nodiscard]] const Script& FindScript(std::uint32_t id) const;

    /**
     * @brief Resolve a breakpoint to the first executable statement at or after its request.
     * @param bp Breakpoint updated on a match.
     * @param script Candidate script.
     * @return Resolved location or an empty string.
     */
    [[nodiscard]] std::string Resolve(Breakpoint& bp, const Script& script);

    /**
     * @brief Create a breakpoint on an existing script or a pending URL.
     * @param params Location and optional condition.
     * @param byUrl Whether to match future scripts by URL.
     * @return Breakpoint ID and resolved locations.
     * @throws std::invalid_argument For an invalid request.
     */
    [[nodiscard]] std::string SetBreakpoint(const Value& params, bool byUrl);

    /**
     * @brief Snapshot frame locations and visible locals for the Sources panel.
     * @return Call frames whose handles remain valid until resume.
     */
    [[nodiscard]] std::string Frames();

    /**
     * @brief Describe primitives by value and retain objects only while a client needs them.
     * @param value Borrowed JS value.
     * @param group Optional group copied to the remote handle.
     * @param byValue Whether to serialize instead of retaining an object.
     * @return Serialized remote object.
     */
    [[nodiscard]] std::string
    Describe(JSValueConst value, std::string_view group = {}, bool byValue = false);

    /**
     * @brief Report own descriptors without invoking user-defined accessors.
     * @param params Object ID and descriptor options.
     * @return Serialized descriptors.
     * @throws std::invalid_argument For an expired handle.
     */
    [[nodiscard]] std::string Properties(const Value& params);

    /**
     * @brief Evaluate a console expression or a watch in a currently suspended call frame.
     * @param params Expression and result options.
     * @param frame Whether to evaluate in a paused frame.
     * @return Serialized result or JavaScript exception details.
     * @throws std::invalid_argument For expired frames or unsupported options.
     */
    [[nodiscard]] std::string Evaluate(const Value& params, bool frame);

    /**
     * @brief Discard only exceptions produced by a debugger operation.
     */
    void ClearException() noexcept;

    /**
     * @brief Lifetime is ordered so every debug handle dies before the context.
     */
    std::shared_ptr<Detail::Runtime> runtime_;
    JSContext*                       context_;

    /**
     * @brief Borrowed server queues and engine hooks bound to this session.
     */
    Transport&    transport_;
    PetDebugHooks hooks_{};

    /**
     * @brief Configured timeouts and the current pause deadline.
     */
    ServerOptions     options_;
    Clock::time_point pause_deadline_{};

    /**
     * @brief Script history is bounded independently of the network queues.
     */
    std::deque<Script> scripts_;
    std::size_t        source_bytes_ = 0;

    /**
     * @brief Breakpoints and remote values retained by the client.
     */
    std::vector<Breakpoint>                    breakpoints_;
    std::map<std::string, Remote, std::less<>> objects_;

    /**
     * @brief Connection, pause and object IDs invalidate stale protocol references.
     */
    std::uint64_t client_   = 0;
    std::uint64_t sequence_ = 0;
    std::string   frame_prefix_;

    /**
     * @brief Statement poll counter and maximum stack depth for stepping, or -1 when idle.
     */
    unsigned int tick_       = 0;
    int          step_depth_ = -1;

    /**
     * @brief Startup handshake, Debugger domain and pause loop state.
     */
    bool ready_   = false;
    bool enabled_ = false;
    bool paused_  = false;

    /**
     * @brief Client pause suppression and independent breakpoint activation.
     */
    bool skip_pauses_        = false;
    bool breakpoints_active_ = true;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SESSION_H

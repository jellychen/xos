/**
 * @file session.cc
 * @brief Implements V8 Inspector sessions and the paused debugger loop.
 */

#include "session.h"

#include "../isolate-state.h"
#include "../runtime.h"
#include "../value-conversion.h"
#include "transport.h"

#include <stdexcept>
#include <utility>

namespace XOS::Interpreter::Inspector {
namespace {

/**
 * @brief V8 requires a positive identifier for the interpreter's only context group.
 */
constexpr int kContextGroup = 1;

/**
 * @brief Keeps reentrant calls from polling inside the active protocol dispatch.
 */
struct DispatchScope {
    /**
     * @brief Mark the start of protocol dispatch.
     * @param dispatching Flag that tracks this session's dispatch state.
     */
    explicit DispatchScope(bool& dispatching) : dispatching_(dispatching) {
        dispatching_ = true;
    }

    /**
     * @brief Clear the dispatch flag when the command loop returns.
     */
    ~DispatchScope() {
        dispatching_ = false;
    }

    /**
     * @brief Session flag borrowed for this dispatch.
     */
    bool& dispatching_;
};

/**
 * @brief View UTF-8 protocol input without copying its bytes.
 * @param message Borrowed text from the transport.
 * @return Inspector string view valid for the lifetime of the input.
 */
v8_inspector::StringView ProtocolText(std::string_view message) {
    return {reinterpret_cast<const std::uint8_t*>(message.data()), message.size()};
}

}  // namespace

/**
 * @brief Attach a V8 Inspector to the interpreter context.
 * @param runtime Shared interpreter runtime.
 * @param transport Local transport borrowed by this session.
 * @param options Startup and pause settings copied during attachment.
 */
Session::Session(
    const std::shared_ptr<Detail::Runtime>& runtime,
    Transport&                              transport,
    const ServerOptions&                    options)
    : runtime_(runtime),
      lock_(runtime_->isolate_),
      transport_(transport),
      pause_timeout_(options.pause_timeout_),
      break_on_start_timeout_(options.break_on_start_timeout_) {
    if (runtime_->isolate_state_->scope_depth_ != 0) {
        throw std::logic_error("cannot attach the debugger during interpreter execution");
    }
    if (pause_timeout_ <= std::chrono::milliseconds::zero() ||
        break_on_start_timeout_ < std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("invalid Inspector timeouts");
    }
    if (runtime_->isolate_state_->inspector_) {
        throw std::runtime_error("an Inspector is already attached to this V8 isolate");
    }

    /**
     * @brief Isolate scopes hold the context while it is registered with V8 Inspector.
     */
    v8::Isolate::Scope isolateScope(runtime_->isolate_);
    v8::HandleScope    handles(runtime_->isolate_);
    const auto         context = runtime_->context_.Get(runtime_->isolate_);
    v8::Context::Scope contextScope(context);

    inspector_ = v8_inspector::V8Inspector::create(runtime_->isolate_, this);
    inspector_->contextCreated({context, kContextGroup, ProtocolText("V8 Interpreter")});
    runtime_->dispatch_inspector_        = [](Session& session) { session.BeforeExecution(); };
    runtime_->inspector_                 = this;
    runtime_->isolate_state_->inspector_ = this;
}

/**
 * @brief Detach protocol state and the context while their V8 isolate is still alive.
 */
Session::~Session() {
    runtime_->inspector_          = nullptr;
    runtime_->dispatch_inspector_ = nullptr;

    /**
     * @brief Isolate scopes keep the context valid through inspector teardown.
     */
    v8::Isolate::Scope isolateScope(runtime_->isolate_);
    v8::HandleScope    handles(runtime_->isolate_);
    const auto         context = runtime_->context_.Get(runtime_->isolate_);
    v8::Context::Scope contextScope(context);

    session_.reset();
    inspector_->contextDestroyed(context);
    inspector_.reset();
    runtime_->isolate_state_->inspector_ = nullptr;
}

/**
 * @brief Service DevTools before the interpreter runs user code.
 */
void Session::BeforeExecution() {
    if (dispatching_ || paused_) {
        return;
    }
    if (break_on_start_timeout_ > std::chrono::milliseconds::zero()) {
        /**
         * @brief One-shot timeout consumed before waiting so later executions run normally.
         */
        const auto timeout = std::exchange(break_on_start_timeout_, std::chrono::milliseconds(0));
        if (WaitForDebugger(timeout)) {
            SchedulePause();
        }
        return;
    }

    Poll();
}

/**
 * @brief Enter V8 and process transport work on the interpreter thread.
 */
void Session::Poll() {
    /**
     * @brief Access to the interpreter's context for inspector evaluations.
     */
    v8::Isolate::Scope isolateScope(runtime_->isolate_);
    v8::HandleScope    handles(runtime_->isolate_);
    v8::Context::Scope contextScope(runtime_->context_.Get(runtime_->isolate_));
    Dispatch();
}

/**
 * @brief Wait until the client finishes attaching or the deadline is reached.
 * @param timeout Maximum wait for the startup protocol message.
 * @return True if the current session received the startup release command.
 */
bool Session::WaitForDebugger(std::chrono::milliseconds timeout) {
    /**
     * @brief Absolute deadline used across connection and command changes.
     */
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        Poll();
        if (debugger_ready_) {
            return true;
        }
        transport_.Wait(client_, deadline);
    } while (std::chrono::steady_clock::now() < deadline);
    Poll();
    return debugger_ready_;
}

/**
 * @brief Schedule a pause so the first statement is available for stepping in Chrome.
 */
void Session::BreakOnNextStatement() {
    Poll();
    if (!session_) {
        throw std::runtime_error("Chrome DevTools has not attached");
    }

    SchedulePause();
}

/**
 * @brief Request a pause without polling again after a successful debugger handshake.
 */
void Session::SchedulePause() {
    /**
     * @brief Access to V8 while setting the next-statement pause.
     */
    v8::Isolate::Scope isolateScope(runtime_->isolate_);
    v8::HandleScope    handles(runtime_->isolate_);
    v8::Context::Scope contextScope(runtime_->context_.Get(runtime_->isolate_));
    // V8 includes the reason and a parsed details object in Debugger.paused.
    session_->schedulePauseOnNextStatement(ProtocolText("other"), ProtocolText("{}"));
}

/**
 * @brief Reconcile client state and process protocol messages while V8 is entered.
 */
void Session::Dispatch() {
    if (dispatching_ || paused_) {
        return;
    }

    /**
     * @brief Avoids processing new commands from a reentrant host function.
     */
    DispatchScope scope(dispatching_);

    /**
     * @brief Snapshot used to discard commands across disconnect and reconnect.
     */
    const auto active = transport_.GetClient();
    if (active != client_) {
        session_.reset();
        client_         = active;
        debugger_ready_ = false;
        if (client_ != 0) {
            session_ = inspector_->connect(
                kContextGroup,
                this,
                {},
                v8_inspector::V8Inspector::kFullyTrusted,
                v8_inspector::V8Inspector::kWaitingForDebugger);
        }
    }

    /**
     * @brief Leave room for application work even if the client continuously sends commands.
     */
    constexpr int kMaxBatch = 64;
    for (int index = 0; session_ && index < kMaxBatch; ++index) {
        auto message = transport_.TakeMessage(client_);
        if (!message) {
            break;
        }
        session_->dispatchProtocolMessage(ProtocolText(*message));
    }
}

/**
 * @brief Process step and resume commands in the nested pause loop.
 * @param contextGroupId Identifier of the group that paused.
 */
void Session::runMessageLoopOnPause(int contextGroupId) {
    if (contextGroupId != kContextGroup || !session_) {
        return;
    }

    paused_ = true;

    /**
     * @brief Deadline for resuming if the debugging client stops responding.
     */
    const auto deadline = std::chrono::steady_clock::now() + pause_timeout_;
    try {
        while (paused_ && transport_.GetClient() == client_ &&
               std::chrono::steady_clock::now() < deadline) {
            if (auto message = transport_.TakeMessage(client_)) {
                session_->dispatchProtocolMessage(ProtocolText(*message));
            } else {
                transport_.Wait(client_, deadline);
            }
        }
    } catch (...) {
        // Exceptions from the transport cannot cross V8's debugger callback boundary.
    }
    if (paused_) {
        // Keep the existing session alive until V8 has left this nested pause loop.
        paused_ = false;
        if (transport_.GetClient() != client_) {
            session_->setSkipAllPauses(true);
        }
        session_->resume();
    }
}

/**
 * @brief Leave the pause loop after the debugger steps or resumes.
 */
void Session::quitMessageLoopOnPause() {
    paused_ = false;
}

/**
 * @brief Signal that the current client has completed its attach handshake.
 * @param contextGroupId Identifier selected by V8.
 */
void Session::runIfWaitingForDebugger(int contextGroupId) {
    if (contextGroupId == kContextGroup) {
        debugger_ready_ = true;
    }
}

/**
 * @brief Expose the persistent interpreter context for inspector commands.
 * @param contextGroupId Identifier requested by V8.
 * @return Matching context or empty handle.
 */
v8::Local<v8::Context> Session::ensureDefaultContextInGroup(int contextGroupId) {
    return contextGroupId == kContextGroup ? runtime_->context_.Get(runtime_->isolate_)
                                           : v8::Local<v8::Context>{};
}

/**
 * @brief Send an inspector command response.
 * @param callId Identifier already serialized into the response.
 * @param message Owned response buffer.
 */
void Session::sendResponse(int callId, std::unique_ptr<v8_inspector::StringBuffer> message) {
    static_cast<void>(callId);
    Send(message->string());
}

/**
 * @brief Send an inspector event.
 * @param message Owned event buffer.
 */
void Session::sendNotification(std::unique_ptr<v8_inspector::StringBuffer> message) {
    Send(message->string());
}

/**
 * @brief Leave queued responses with the asynchronous transport writer.
 */
void Session::flushProtocolNotifications() {
}

/**
 * @brief Forward an encoded inspector message while its V8 buffer is valid.
 * @param message Encoded message borrowed during the send.
 */
void Session::Send(v8_inspector::StringView message) {
    try {
        if (message.is8Bit()) {
            transport_.Send(
                client_, {reinterpret_cast<const char*>(message.characters8()), message.length()});
        } else {
            /**
             * @brief Handles and text for UTF-16 messages that need WebSocket UTF-8 encoding.
             */
            v8::HandleScope handles(runtime_->isolate_);
            const auto      text = Detail::RequireLocal(
                v8::String::NewFromTwoByte(
                    runtime_->isolate_,
                    message.characters16(),
                    v8::NewStringType::kNormal,
                    static_cast<int>(message.length())));
            transport_.Send(client_, Detail::ReadString(runtime_->isolate_, text));
        }
    } catch (...) {
        // A failed network write must not unwind through V8.
    }
}

}  // namespace XOS::Interpreter::Inspector

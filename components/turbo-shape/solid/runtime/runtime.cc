/**
 * @file runtime.cc
 * @brief Maintains isolated operation codes and application error associations.
 * @details C++20 adaptation of SolidCraft runtime and SolidCore sessions. See solid/NOTICE.
 */

#include "runtime.h"

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Each worker owns distinct session, native and translated records. No borrowed text escapes
 * the caller.
 */
struct ThreadState {
    /**
     * @brief Geometry policy and number of active guards.
     */
    Rigor       rigor_{Rigor::CERTIFIED};
    std::size_t depth_{};

    /**
     * @brief A second refusable call cannot enter while the outer one is running.
     */
    bool session_{};

    /**
     * @brief One-shot operations code independent of the two persistent adapter slots.
     */
    std::optional<FailureCode> pending_;

    /**
     * @brief Last native code and its exact nonlocalized message.
     */
    std::optional<std::pair<FailureCode, std::string>> retained_;

    /**
     * @brief Last translated error and its original identity.
     */
    std::optional<std::pair<RuntimeError, FailureCode>> translated_;
};

/**
 * @brief State of the calling thread, destroyed at its exit.
 */
thread_local ThreadState state;

}

/**
 * @brief Installs a plain guard or marks the thread as executing a session.
 * @param session True for the outer refusable operation.
 */
Runtime::Scope::Scope(bool session) noexcept : session_(session) {
    ++state.depth_;
    if (session_) {
        state.session_ = true;
    }
}

/**
 * @brief Restores the enclosing guard.
 */
Runtime::Scope::~Scope() {
    --state.depth_;
    if (session_) {
        state.session_ = false;
    }
}

/**
 * @brief Tests whether a refusable session is already executing on this thread.
 * @return True if reentry must be refused.
 */
bool Runtime::InSession() noexcept {
    return state.session_;
}

/**
 * @brief Checks if this thread is inside a protected callback.
 * @return True while a guard or session is active.
 */
bool Runtime::IsGuarded() noexcept {
    return state.depth_ != 0;
}

/**
 * @brief Replaces the geometry policy on the calling thread.
 * @param rigor Policy for subsequent calls.
 * @return Previous policy to restore after the caller's work.
 */
Rigor Runtime::SetThreadRigor(Rigor rigor) noexcept {
    return std::exchange(state.rigor_, rigor);
}

/**
 * @brief Reads the geometry policy of the calling thread.
 * @return Current policy, certified by default.
 */
Rigor Runtime::ThreadRigor() noexcept {
    return state.rigor_;
}

/**
 * @brief Sets the one-shot code of an operation failure.
 * @param call Public operation name.
 * @param kind Stable refusal or exception name.
 */
void Runtime::Note(std::string_view call, std::string_view kind) {
    state.pending_ = FailureCode{std::string(call), 0, std::string(kind)};
}

/**
 * @brief Converts an escaped C++ exception to the internal error used by the guard.
 * @param what Name of the guarded operation.
 * @param exception Captured non-null exception pointer.
 * @return Owned typed error.
 */
RuntimeError Runtime::Internal(std::string_view what, std::exception_ptr exception) {
    auto message = std::string(what) + ": ";
    try {
        std::rethrow_exception(exception);
    } catch (const std::exception& e) {
        message += e.what();
    } catch (const std::string& text) {
        message += text;
    } catch (const char* text) {
        if (text) {
            message += text;
        }
    } catch (...) {
        /*
         * An opaque payload retains just the operation name.
         */
    }
    return {RuntimeErrorKind::INTERNAL, std::move(message)};
}

/**
 * @brief Takes the last failed session's code on the calling thread.
 * @return Owned code or no value if already taken.
 */
std::optional<FailureCode> Runtime::TakeFailureCode() noexcept {
    return std::exchange(state.pending_, std::nullopt);
}

/**
 * @brief Stores a native adapter failure on this thread independently of the session code.
 * @param code Stable identity to retain.
 * @param message Original display text to match inside later errors.
 */
void Runtime::RecordFailure(FailureCode code, std::string message) {
    state.retained_.emplace(std::move(code), std::move(message));
}

/**
 * @brief Forgets the retained adapter failure and any translated association on this thread.
 */
void Runtime::ClearFailures() noexcept {
    state.retained_.reset();
    state.translated_.reset();
}

/**
 * @brief Reads the retained adapter failure without consuming it.
 * @return Owned copy of its code or no value.
 */
std::optional<FailureCode> Runtime::LastFailure() {
    if (state.retained_) {
        return state.retained_->first;
    }
    return {};
}

/**
 * @brief Checks for a nonempty native message inside an application error.
 * @param error Full text including any added context.
 * @return Retained code when the message is present verbatim.
 */
std::optional<FailureCode> Runtime::FailureCodeIn(std::string_view error) {
    if (state.retained_) {
        const auto& [code, message] = *state.retained_;
        if (!message.empty() && error.find(message) != std::string_view::npos) {
            return code;
        }
    }
    return {};
}

/**
 * @brief Recovers the code of a translated or verbatim application error.
 * @param error Typed error to match.
 * @return Translated code first, otherwise the code found in the displayed message.
 */
std::optional<FailureCode> Runtime::FailureCodeFor(const RuntimeError& error) {
    if (state.translated_ && state.translated_->first == error) {
        return state.translated_->second;
    }
    if (!state.retained_) {
        return {};
    }
    return FailureCodeIn(error.Text());
}

/**
 * @brief Associates one reworded error with its original failure on this thread.
 * @param error Translated error.
 * @param code Original code or no value to erase the association.
 * @return The same translated error.
 */
RuntimeError Runtime::WithCode(RuntimeError error, std::optional<FailureCode> code) {
    if (code) {
        state.translated_.emplace(error, std::move(*code));
    } else {
        state.translated_.reset();
    }
    return error;
}

/**
 * @brief Recognizes an uncomputed fillet or chamfer corner by its stable numeric kind.
 * @param code Failure of any class.
 * @return True only for the SolidCore corner-edge kind.
 */
bool Runtime::CornerEdgesNotComputed(const FailureCode& code) noexcept {
    constexpr std::uint16_t kCornerEdgesNotComputed = 134;
    return code.kind_ == kCornerEdgesNotComputed;
}

}

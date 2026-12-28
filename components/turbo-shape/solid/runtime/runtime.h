/**
 * @file runtime.h
 * @brief Guards application work and tracks failures and geometry policy on the calling thread.
 * @details C++20 adaptation of SolidCraft runtime and SolidCore sessions. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_RUNTIME_H
#define TS_SOLID_RUNTIME_RUNTIME_H

#include "failure-code.h"
#include "runtime-error.h"
#include "work-scope.h"

#include <exception>
#include <functional>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace XOS::TS::Solid {

/**
 * @brief Geometry verification policy for this thread's calls. New threads start certified.
 */
enum class Rigor {
    /**
     * @brief Request a bound on the resulting geometric error.
     */
    CERTIFIED,

    /**
     * @brief Permit sampling when the operation offers that policy.
     */
    FAST
};

/**
 * @brief Recoverable operation result, with the original typed refusal in the second alternative.
 * @tparam T Successful answer.
 * @tparam R Caller-defined refusal.
 */
template <class T, class R = std::string>
using Refusable = std::variant<T, R>;

/**
 * @brief Guarded result with a recovered error in the second alternative.
 * @tparam T Successful answer or a nested Refusable. Void is represented by a monostate.
 */
template <class T>
using GuardResult =
    std::variant<std::conditional_t<std::is_void_v<T>, std::monostate, T>, RuntimeError>;

/**
 * @brief Thread-local guards and failure records shared by kernel adapters.
 * @details A session code is consumed by TakeFailureCode. ClearFailures clears only the retained
 * and translated adapter records.
 */
class Runtime {
public:

    /**
     * @brief Executes one callable, converting an exception to an internal error without changing
     * the session code.
     * @tparam F Invocable returning an owned value or void.
     * @param what Name prepended to an exception.
     * @param work Synchronous callable invoked once on this thread.
     * @return Its result, a monostate for void, or a recovered internal error.
     */
    template <class F>
    [[nodiscard]] static auto Guarded(std::string_view what, F&& work)
        -> GuardResult<std::invoke_result_t<F>> {
        using Value = std::invoke_result_t<F>;
        const Scope scope(false);
        try {
            if constexpr (std::is_void_v<Value>) {
                std::invoke(std::forward<F>(work));
                return GuardResult<Value>(std::in_place_index<0>);
            } else {
                return GuardResult<Value>(
                    std::in_place_index<0>, std::invoke(std::forward<F>(work)));
            }
        } catch (...) {
            return GuardResult<Value>(
                std::in_place_index<1>, Internal(what, std::current_exception()));
        }
    }

    /**
     * @brief Runs a refusable operation with entry and exit cancellation checks and records its
     * failure code.
     * @tparam F Callable returning Refusable with a value or its typed refusal.
     * @param call Operation name copied into the code on failure.
     * @param kind Stable name of this operation's refusal.
     * @param work Synchronous callable, skipped on cancellation or reentry.
     * @return Original nested answer or an outer error for cancellation, reentry or exception.
     */
    template <class F>
    [[nodiscard]] static auto
    GuardedRefusable(std::string_view call, std::string_view kind, F&& work)
        -> GuardResult<std::invoke_result_t<F>> {
        using Answer = std::invoke_result_t<F>;
        using Result = GuardResult<Answer>;
        static_assert(std::variant_size_v<Answer> == 2);
        if (InSession()) {
            return Result(
                std::in_place_index<1>,
                RuntimeErrorKind::FAILED,
                "solidcore-ops was called from inside a call or the failure callback");
        }
        const auto token     = WorkScope::Current().token_;
        const auto cancelled = [&] { return token && token->IsCancelled(); };
        if (cancelled()) {
            return Result(std::in_place_index<1>, RuntimeErrorKind::FAILED, "cancelled");
        }

        const Scope scope(true);
        auto        answer  = Guarded(call, std::forward<F>(work));
        const bool  stopped = cancelled();
        if (answer.index() == 1) {
            Note(call, "Internal");
        } else if (stopped) {
            return Result(std::in_place_index<1>, RuntimeErrorKind::FAILED, "cancelled");
        } else if (std::get<0>(answer).index() == 1) {
            Note(call, kind);
        }
        return answer;
    }

    /**
     * @brief Checks if this thread is inside a protected callback.
     * @return True while a guard or session is active.
     */
    [[nodiscard]] static bool IsGuarded() noexcept;

    /**
     * @brief Replaces the geometry policy on the calling thread.
     * @param rigor Policy for subsequent calls.
     * @return Previous policy to restore after the caller's work.
     */
    [[nodiscard]] static Rigor SetThreadRigor(Rigor rigor) noexcept;

    /**
     * @brief Reads the geometry policy of the calling thread.
     * @return Current policy, certified by default.
     */
    [[nodiscard]] static Rigor ThreadRigor() noexcept;

    /**
     * @brief Takes the last failed session's code on the calling thread.
     * @return Owned code or no value if already taken.
     */
    [[nodiscard]] static std::optional<FailureCode> TakeFailureCode() noexcept;

    /**
     * @brief Stores a native adapter failure on this thread independently of the session code.
     * @param code Stable identity to retain.
     * @param message Original display text to match inside later errors.
     */
    static void RecordFailure(FailureCode code, std::string message);

    /**
     * @brief Forgets the retained adapter failure and any translated association on this thread.
     */
    static void ClearFailures() noexcept;

    /**
     * @brief Reads the retained adapter failure without consuming it.
     * @return Owned copy of its code or no value.
     */
    [[nodiscard]] static std::optional<FailureCode> LastFailure();

    /**
     * @brief Checks for a nonempty native message inside an application error.
     * @param error Full text including any added context.
     * @return Retained code when the message is present verbatim.
     */
    [[nodiscard]] static std::optional<FailureCode> FailureCodeIn(std::string_view error);

    /**
     * @brief Recovers the code of a translated or verbatim application error.
     * @param error Typed error to match.
     * @return Translated code first, otherwise the code found in the displayed message.
     */
    [[nodiscard]] static std::optional<FailureCode> FailureCodeFor(const RuntimeError& error);

    /**
     * @brief Associates one reworded error with its original failure on this thread.
     * @param error Translated error.
     * @param code Original code or no value to erase the association.
     * @return The same translated error.
     */
    [[nodiscard]] static RuntimeError WithCode(RuntimeError error, std::optional<FailureCode> code);

    /**
     * @brief Recognizes an uncomputed fillet or chamfer corner by its stable numeric kind.
     * @param code Failure of any class.
     * @return True only for the SolidCore corner-edge kind.
     */
    [[nodiscard]] static bool CornerEdgesNotComputed(const FailureCode& code) noexcept;

private:

    /**
     * @brief Balances nesting during exception unwinding and forbids nested operations.
     */
    struct Scope {
        /**
         * @brief Installs a plain guard or marks the thread as executing a session.
         * @param session True for the outer refusable operation.
         */
        explicit Scope(bool session) noexcept;

        /**
         * @brief Restores the enclosing guard.
         */
        ~Scope();

        /**
         * @brief True if this guard owns the reentry restriction.
         */
        bool session_;
    };

    /**
     * @brief Tests whether a refusable session is already executing on this thread.
     * @return True if reentry must be refused.
     */
    [[nodiscard]] static bool InSession() noexcept;

    /**
     * @brief Sets the one-shot code of an operation failure.
     * @param call Public operation name.
     * @param kind Stable refusal or exception name.
     */
    static void Note(std::string_view call, std::string_view kind);

    /**
     * @brief Converts an escaped C++ exception to the internal error used by the guard.
     * @param what Name of the guarded operation.
     * @param exception Captured non-null exception pointer.
     * @return Owned typed error.
     */
    [[nodiscard]] static RuntimeError Internal(std::string_view what, std::exception_ptr exception);
};

}

#endif

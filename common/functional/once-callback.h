/**
 * @file once-callback.h
 * @brief Owns a move-only callable that can be consumed once.
 */

#ifndef COMMON_FUNCTIONAL_ONCE_CALLBACK_H
#define COMMON_FUNCTIONAL_ONCE_CALLBACK_H

#include "any_invocable.h"

#include <concepts>
#include <functional>
#include <type_traits>
#include <utility>

namespace XOS::Common {

namespace Detail {

/**
 * @brief Require a target to satisfy the requested signature without creating a temporary
 *        for a reference result.
 * @tparam R Requested result type.
 * @tparam Callable Target invocation type.
 * @tparam Args Invocation arguments.
 */
template <class R, class Callable, class... Args>
concept CallbackTarget =
    std::is_invocable_r_v<R, Callable, Args...> &&
    (!std::is_reference_v<R> || (std::is_reference_v<std::invoke_result_t<Callable, Args...>> &&
                                 std::is_convertible_v<
                                     std::add_pointer_t<std::invoke_result_t<Callable, Args...>>,
                                     std::add_pointer_t<R>>));

}  // namespace Detail

/**
 * @brief Primary declaration, specialized for a function signature.
 * @tparam Signature Return and argument types of the invocation.
 */
template <class Signature>
class OnceCallback;

/**
 * @brief Owns a callable with move-only captures and clears it before invoking it.
 * @tparam R Invocation result type.
 * @tparam Args Invocation argument types.
 * @details Instances are movable between threads. Access to the same instance needs
 *          external synchronization. Any returned references must outlive the callable.
 */
template <class R, class... Args>
class OnceCallback<R(Args...)> final {
public:

    /**
     * @brief Construct an empty callback.
     */
    OnceCallback() noexcept = default;

    /**
     * @brief Own a callable, copying lvalues and moving rvalues.
     * @tparam Callable Concrete callable type deduced from the argument.
     * @param callable Target invocable as an rvalue with Args. A null function or member pointer
     *                 yields an empty callback.
     * @throws std::bad_alloc If target allocation fails.
     * @throws Any exception from initializing the stored callable.
     */
    template <class Callable>
        requires(
            !std::same_as<std::decay_t<Callable>, OnceCallback> &&
            std::is_constructible_v<std::decay_t<Callable>, Callable> &&
            Detail::CallbackTarget<R, std::decay_t<Callable> &&, Args...>)
    explicit OnceCallback(Callable&& callable) : target_(std::forward<Callable>(callable)) {
    }

    /**
     * @brief Transfer the callable and leave the source empty.
     * @param other Callback to move from.
     */
    OnceCallback(OnceCallback&& other) noexcept : target_(std::move(other.target_)) {
        other.target_ = nullptr;
    }

    /**
     * @brief Install a transferred callable before releasing the previous target.
     * @param other Callback to move from.
     * @return This instance.
     */
    OnceCallback& operator=(OnceCallback&& other) noexcept {
        if (this != &other) {
            OnceCallback replacement(std::move(other));
            // A retired capture can reenter this callback after the replacement is installed.
            Storage retired(std::move(target_));
            target_ = std::move(replacement.target_);
        }
        return *this;
    }

    /**
     * @brief Check whether an invocation target is present.
     * @return True while the callback owns a target.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(target_);
    }

    /**
     * @brief Consume and dispatch the callable.
     * @param args Values forwarded to the target.
     * @return The target's result, if any.
     * @throws std::bad_function_call If the callback is empty.
     * @throws Any exception emitted by the target. The callback remains consumed.
     */
    R Run(Args... args) && {
        if (!target_) {
            throw std::bad_function_call();
        }
        // Keep the target alive locally even if execution destroys the callback owner.
        auto target = std::move(target_);
        target_     = nullptr;
        return std::move(target)(std::forward<Args>(args)...);
    }

private:

    /**
     * @brief Erases the target while forwarding the arguments already owned by Run().
     * @details The internal signature borrows those arguments so erasure does not introduce
     *          another move before a cancellation wrapper consumes its generation.
     */
    using Storage = AnyInvocable<R(Args&&...) &&>;

    /**
     * @brief Move-only target with inline storage for eligible callables.
     */
    Storage target_;
};

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_ONCE_CALLBACK_H

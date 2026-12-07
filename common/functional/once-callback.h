/**
 * @file once-callback.h
 * @brief Owns a move-only callable that can be consumed once.
 */

#ifndef COMMON_FUNCTIONAL_ONCE_CALLBACK_H
#define COMMON_FUNCTIONAL_ONCE_CALLBACK_H

#include <concepts>
#include <functional>
#include <memory>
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
    explicit OnceCallback(Callable&& callable) {
        // Use one type-erased allocation and borrow its type through the two function pointers.
        using Target = std::decay_t<Callable>;
        if constexpr (std::is_pointer_v<Target> || std::is_member_pointer_v<Target>) {
            if (callable == nullptr) {
                return;
            }
        }
        target_ = Storage(new Target(std::forward<Callable>(callable)), &Delete<Target>);
        invoke_ = &Invoke<Target>;
    }

    /**
     * @brief Transfer the callable and leave the source empty.
     * @param other Callback to move from.
     */
    OnceCallback(OnceCallback&& other) noexcept = default;

    /**
     * @brief Install a transferred callable before releasing the previous target.
     * @param other Callback to move from.
     * @return This instance.
     */
    OnceCallback& operator=(OnceCallback&& other) noexcept {
        OnceCallback replacement(std::move(other));
        // A retired capture can invoke or replace this callback during its destruction.
        target_.swap(replacement.target_);
        std::swap(invoke_, replacement.invoke_);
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
        return invoke_(target.get(), std::forward<Args>(args)...);
    }

private:

    /**
     * @brief Erased ownership with a function that destroys the original target type.
     */
    using Storage = std::unique_ptr<void, void (*)(void*)>;

    /**
     * @brief Destroy an erased callable.
     * @tparam Target Stored concrete type.
     * @param address Original allocation cast to void.
     */
    template <class Target>
    static void Delete(void* address) noexcept {
        delete static_cast<Target*>(address);
    }

    /**
     * @brief Invoke the original callable using its concrete type.
     * @tparam Target Stored concrete type.
     * @param address Address of the callable.
     * @param args Invocation arguments.
     * @return The target's result, if any.
     * @throws Any exception emitted by the target.
     */
    template <class Target>
    static R Invoke(void* address, Args&&... args) {
        if constexpr (std::is_void_v<R>) {
            std::invoke(std::move(*static_cast<Target*>(address)), std::forward<Args>(args)...);
        } else {
            return std::invoke(
                std::move(*static_cast<Target*>(address)), std::forward<Args>(args)...);
        }
    }

    /**
     * @brief Owned target. An empty target never invokes its deleter.
     */
    Storage target_{nullptr, nullptr};

    /**
     * @brief Type-specific dispatcher consulted only while a target is present.
     */
    R (*invoke_)(void*, Args&&...) = nullptr;
};

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_ONCE_CALLBACK_H

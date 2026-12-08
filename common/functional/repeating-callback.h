/**
 * @file repeating-callback.h
 * @brief Shares a repeatedly invocable callable without copying its captures.
 */

#ifndef COMMON_FUNCTIONAL_REPEATING_CALLBACK_H
#define COMMON_FUNCTIONAL_REPEATING_CALLBACK_H

#include "once-callback.h"

#include <concepts>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Common {

/**
 * @brief Primary declaration, specialized for an invocation signature.
 * @tparam Signature Return and argument types.
 */
template <class Signature>
class RepeatingCallback;

/**
 * @brief A copyable handle to a callable invoked as an lvalue.
 * @tparam R Invocation result type.
 * @tparam Args Invocation argument types.
 * @details Copies share the target and its state, including move-only captures. Synchronize
 *          shared mutable targets externally. Returned references must remain valid on their own.
 */
template <class R, class... Args>
class RepeatingCallback<R(Args...)> final {
public:

    /**
     * @brief Construct an empty callback.
     */
    RepeatingCallback() noexcept = default;

    /**
     * @brief Own a callable by moving rvalues or copying lvalues.
     * @tparam Callable Concrete callable type.
     * @param callable Target invocable as an lvalue. A null function or member pointer is empty.
     * @throws std::bad_alloc If target allocation fails.
     * @throws Any exception from constructing the callable.
     */
    template <class Callable>
        requires(
            !std::same_as<std::decay_t<Callable>, RepeatingCallback> &&
            std::is_constructible_v<std::decay_t<Callable>, Callable> &&
            Detail::CallbackTarget<R, std::decay_t<Callable>&, Args...>)
    explicit RepeatingCallback(Callable&& callable) {
        using Target = std::decay_t<Callable>;
        if constexpr (std::is_pointer_v<Target> || std::is_member_pointer_v<Target>) {
            if (callable == nullptr) {
                return;
            }
        }
        target_ = std::make_shared<Target>(std::forward<Callable>(callable));
        invoke_ = &Invoke<Target>;
    }

    /**
     * @brief Construct a callable directly in shared storage, including immovable targets.
     * @tparam Target Concrete callable type retained by the callback.
     * @tparam ConstructorArgs Types forwarded to the target's constructor.
     * @param args Arguments for constructing the target.
     * @throws std::bad_alloc If target allocation fails.
     * @throws Any exception from constructing the target.
     */
    template <class Target, class... ConstructorArgs>
        requires(std::is_class_v<Target> && std::same_as<Target, std::remove_cv_t<Target>> &&
                 std::is_constructible_v<Target, ConstructorArgs...> &&
                 Detail::CallbackTarget<R, Target&, Args...>)
    explicit RepeatingCallback(std::in_place_type_t<Target>, ConstructorArgs&&... args)
        : target_(std::make_shared<Target>(std::forward<ConstructorArgs>(args)...)),
          invoke_(&Invoke<Target>) {
    }

    /**
     * @brief Share the same callable without copying its captures.
     * @param other Callback to share.
     */
    RepeatingCallback(const RepeatingCallback& other) noexcept = default;

    /**
     * @brief Transfer the callable and leave the source empty.
     * @param other Callback to move from.
     */
    RepeatingCallback(RepeatingCallback&& other) noexcept = default;

    /**
     * @brief Install a replacement before releasing the old target.
     * @param other Callback moved or shared into the assignment.
     * @return This callback.
     */
    RepeatingCallback& operator=(RepeatingCallback other) noexcept {
        target_.swap(other.target_);
        std::swap(invoke_, other.invoke_);
        return *this;
    }

    /**
     * @brief Check whether the callback owns a target.
     * @return True when callable.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(target_);
    }

    /**
     * @brief Invoke the retained target.
     * @param args Values forwarded to the target.
     * @return The target's result, if any.
     * @throws std::bad_function_call If the callback is empty.
     * @throws Any exception from the target.
     */
    R Run(Args... args) const {
        auto target = target_;
        if (!target) {
            throw std::bad_function_call();
        }
        // A target can replace or destroy its last external callback handle during invocation.
        return invoke_(target.get(), std::forward<Args>(args)...);
    }

private:

    /**
     * @brief Dispatch through the concrete callable type.
     * @tparam Target Stored target type.
     * @param address Address retained by Run().
     * @param args Arguments forwarded to the target.
     * @return The target's result, if any.
     */
    template <class Target>
    static R Invoke(void* address, Args&&... args) {
        if constexpr (std::is_void_v<R>) {
            std::invoke(*static_cast<Target*>(address), std::forward<Args>(args)...);
        } else {
            return std::invoke(*static_cast<Target*>(address), std::forward<Args>(args)...);
        }
    }

    // Target ownership and the dispatcher for its erased type.

    /**
     * @brief Shares the bound callable and its captured state across copies.
     */
    std::shared_ptr<void> target_;

    /**
     * @brief Type-erased trampoline for invoking the retained callable.
     */
    R (*invoke_)(void*, Args&&...) = nullptr;
};

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_REPEATING_CALLBACK_H

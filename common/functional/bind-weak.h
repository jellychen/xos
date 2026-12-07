/**
 * @file bind-weak.h
 * @brief Binds a member invocation that skips expired receivers.
 */

#ifndef COMMON_FUNCTIONAL_BIND_WEAK_H
#define COMMON_FUNCTIONAL_BIND_WEAK_H

#include "once-callback.h"
#include "repeating-callback.h"
#include "../memory/weak-ptr.h"

#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Common {

/**
 * @brief Bind a fully specified member call for one execution on the receiver's sequence.
 * @tparam T Receiver object type.
 * @tparam Method Member function pointer type.
 * @tparam Args Argument types retained in the closure.
 * @param receiver Weak reference to the object to call.
 * @param method Member to invoke, or null for an empty callback.
 * @param args Arguments retained and forwarded as rvalues when invoked.
 * @return Move-only callback that skips invalidated receivers.
 * @throws std::bad_alloc If callback storage cannot be allocated.
 * @throws Any exception from constructing bound arguments.
 */
template <class T, class Method, class... Args>
    requires(
        std::is_member_function_pointer_v<Method> &&
        std::is_invocable_v<Method, T*, std::decay_t<Args> && ...>)
[[nodiscard]] OnceCallback<void()>
BindWeakOnce(WeakPtr<T> receiver, Method method, Args&&... args) {
    if (method == nullptr) {
        return {};
    }
    return OnceCallback<void()>(
        [receiver = std::move(receiver),
         method,
         bound = std::tuple<std::decay_t<Args>...>(std::forward<Args>(args)...)]() mutable {
            if (auto* target = receiver.Get()) {
                std::apply(
                    [&](auto&&... values) {
                        std::invoke(method, target, std::forward<decltype(values)>(values)...);
                    },
                    std::move(bound));
            }
        });
}

/**
 * @brief Bind a fully specified member call for repeat execution on the receiver's sequence.
 * @tparam T Receiver object type.
 * @tparam Method Member function pointer type.
 * @tparam Args Argument types retained in the closure.
 * @param receiver Weak reference to the object to call.
 * @param method Member to invoke, or null for an empty callback.
 * @param args Arguments retained and passed as lvalues on each invocation.
 * @return Repeating callback that skips invalidated receivers.
 * @throws std::bad_alloc If callback storage cannot be allocated.
 * @throws Any exception from constructing bound arguments.
 */
template <class T, class Method, class... Args>
    requires(
        std::is_member_function_pointer_v<Method> &&
        std::is_invocable_v<Method, T*, std::decay_t<Args>&...>)
[[nodiscard]] RepeatingCallback<void()>
BindWeakRepeating(WeakPtr<T> receiver, Method method, Args&&... args) {
    if (method == nullptr) {
        return {};
    }
    return RepeatingCallback<void()>(
        [receiver = std::move(receiver),
         method,
         bound = std::tuple<std::decay_t<Args>...>(std::forward<Args>(args)...)]() mutable {
            if (auto* target = receiver.Get()) {
                std::apply([&](auto&... values) { std::invoke(method, target, values...); }, bound);
            }
        });
}

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_BIND_WEAK_H

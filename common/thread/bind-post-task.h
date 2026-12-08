/**
 * @file bind-post-task.h
 * @brief Adapts typed callbacks to run asynchronously on a different task sequence.
 */

#ifndef COMMON_THREAD_BIND_POST_TASK_H
#define COMMON_THREAD_BIND_POST_TASK_H

#include "sequenced-task-runner.h"
#include "../diagnostics/check.h"
#include "../functional/once-callback.h"
#include "../functional/repeating-callback.h"

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Require an owned argument that can be passed through the original signature.
 * @tparam Arg Parameter type carried across the queue.
 */
template <class Arg>
concept PostableArgument =
    (!std::is_lvalue_reference_v<Arg> || std::is_const_v<std::remove_reference_t<Arg>>) &&
    std::is_constructible_v<std::decay_t<Arg>, Arg&&> &&
    std::is_convertible_v<std::decay_t<Arg>&&, Arg>;

/**
 * @brief Own a callback and route invocation and unused captures through a posting handle.
 * @tparam Callback Once or repeating target type.
 * @tparam Args Parameters carried to the target sequence.
 */
template <class Callback, class... Args>
class PostTaskCallback final {
public:

    /**
     * @brief Retain the receiving sequence and the callback to dispatch there.
     * @param runner Handle for the receiving queue.
     * @param callback Nonempty callback moved into the adapter.
     */
    PostTaskCallback(SequencedTaskRunner runner, Callback callback) noexcept
        : runner_(std::move(runner)), callback_(std::move(callback)) {
        CHECK(callback_);
    }

    /**
     * @brief Move the adapter without posting cleanup for the source.
     * @param other Adapter to consume.
     */
    PostTaskCallback(PostTaskCallback&& other) noexcept = default;

    /**
     * @brief Attempt to release an unused or repeating target on the receiving sequence.
     */
    ~PostTaskCallback() {
        if (!callback_) {
            return;
        }
        try {
            auto cleanup = OnceCallback<void()>(
                [retained = std::move(callback_)] { static_cast<void>(retained); });
            static_cast<void>(runner_.TryPost(std::move(cleanup)));
        } catch (...) {
            // Releasing the retained target locally also covers failure to allocate a task.
        }
    }

    /**
     * @brief Own the invocation arguments and post a task without running the target inline.
     * @param args Arguments copied or moved according to their parameter types.
     * @throws Any exception raised by storing arguments or allocating task storage.
     */
    void operator()(Args&&... args) {
        if constexpr (std::same_as<Callback, OnceCallback<void()>>) {
            // The input already has the queue's task type.
            auto task = std::move(callback_);
            static_cast<void>(runner_.TryPost(std::move(task)));
        } else {
            auto task = OnceCallback<void()>(
                [bound  = std::tuple<std::decay_t<Args>...>(std::forward<Args>(args)...),
                 target = ShareOrConsume()]() mutable {
                    std::apply(
                        [&target](auto&... values) {
                            std::move(target).Run(std::forward<Args>(values)...);
                        },
                        bound);
                });
            static_cast<void>(runner_.TryPost(std::move(task)));
        }
    }

private:

    /**
     * @brief Hand a once target to its task or share a repeating target's existing storage.
     * @return Callback held by a pending invocation.
     */
    [[nodiscard]] Callback ShareOrConsume() noexcept {
        if constexpr (std::same_as<Callback, OnceCallback<void(Args...)>>) {
            return std::move(callback_);
        } else {
            return callback_;
        }
    }

    // The destination is weakly linked to its owner; callback captures have independent lifetime.

    /**
     * @brief Copyable endpoint to which invocations are posted.
     */
    SequencedTaskRunner runner_;

    /**
     * @brief Stored callable whose invocation is redirected to the target sequence.
     */
    Callback callback_;
};

}  // namespace Detail

/**
 * @brief Post a typed once callback to a receiver sequence when the returned callback runs.
 * @tparam Args Parameters whose decayed values can be owned by the queued task.
 * @param runner Receiving queue from a RunLoop or TaskRunner.
 * @param callback Nonempty target consumed by this adapter.
 * @return Once callback with the original signature.
 * @details Values are moved when possible, and const lvalue references are copied into task
 *          storage. Mutable lvalue reference parameters are excluded. Borrowing types such as
 *          pointers and views retain their borrowing contract. A full or closed queue drops the
 *          invocation. An unused target is posted for cleanup when possible. Rejected or discarded
 *          tasks release captures under the queue's normal destruction rules.
 * @throws std::bad_alloc If adapter storage cannot be allocated.
 */
template <Detail::PostableArgument... Args>
[[nodiscard]] OnceCallback<void(Args...)> BindPostTask(
    SequencedTaskRunner         runner,
    OnceCallback<void(Args...)> callback) {
    using Adapter = Detail::PostTaskCallback<OnceCallback<void(Args...)>, Args...>;
    return OnceCallback<void(Args...)>(Adapter(std::move(runner), std::move(callback)));
}

/**
 * @brief Post a typed repeating callback to a receiver sequence for each invocation.
 * @tparam Args Parameters whose decayed values can be owned by each queued task.
 * @param runner Receiving queue from a RunLoop or TaskRunner.
 * @param callback Nonempty target whose storage is shared with queued tasks.
 * @return Repeating callback with the original signature.
 * @details Posting copies share adapter state and can issue concurrent calls to the same
 *          destination. Argument ownership and queue rejection follow the once overload.
 * @throws std::bad_alloc If adapter storage cannot be allocated.
 */
template <Detail::PostableArgument... Args>
[[nodiscard]] RepeatingCallback<void(Args...)> BindPostTask(
    SequencedTaskRunner              runner,
    RepeatingCallback<void(Args...)> callback) {
    using Adapter = Detail::PostTaskCallback<RepeatingCallback<void(Args...)>, Args...>;
    return RepeatingCallback<void(Args...)>(
        std::in_place_type<Adapter>, std::move(runner), std::move(callback));
}

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BIND_POST_TASK_H

/**
 * @file async.h
 * @brief Dispatches native crypto operations through a caller-owned scheduler.
 */

#ifndef XOS_CRYPTO_ASYNC_H
#define XOS_CRYPTO_ASYNC_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include <future>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Crypto {

/**
 * @brief Queues a bound operation and captures its result or exception in a future.
 * @tparam Schedule Callable accepting a copyable, one-shot work item.
 * @tparam Operation Nullary operation that owns all input data needed by the worker.
 * @param schedule Scheduler that accepts the work or reports rejection by throwing.
 * @param operation Bound synchronous crypto operation to run.
 * @return Future fulfilled by the scheduled operation.
 */
template <class Schedule, class Operation>
[[nodiscard]] auto Submit(Schedule&& schedule, Operation&& operation) {
    using Result = std::invoke_result_t<std::decay_t<Operation>&>;
    auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<Operation>(operation));
    auto future = task->get_future();
    std::forward<Schedule>(schedule)([task = std::move(task)] { (*task)(); });
    return future;
}

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif

/**
 * @file completed-future.h
 * @brief Creates ready Bluetooth futures without spawning a thread.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_COMPLETED_FUTURE_H
#define XOS_IO_BLUETOOTH_BACKEND_COMPLETED_FUTURE_H

#include <future>
#include <utility>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Returns a ready future for work completed on the calling thread.
 * @tparam T Type of the future result.
 * @tparam Value Value accepted by the result type.
 * @param value Successful result or its error.
 * @return Ready future containing the result.
 */
template <typename T, typename Value>
std::future<T> CompletedFuture(Value&& value) {
    std::promise<T> promise;
    auto            future = promise.get_future();
    promise.set_value(T(std::forward<Value>(value)));
    return future;
}

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_COMPLETED_FUTURE_H

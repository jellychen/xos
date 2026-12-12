/**
 * @file result.h
 * @brief Completes unavailable operations without allocating a worker or touching media.
 */

#ifndef XOS_AV_UNSUPPORTED_RESULT_H
#define XOS_AV_UNSUPPORTED_RESULT_H

#include "../async.h"
#include "../error.h"

#include <utility>

namespace XOS::AV::Detail {

/**
 * @brief Fail before attempting I/O or device setup.
 * @tparam T Normal operation payload.
 * @return A typed failure shared by playback, probing and editing.
 */
template <class T = void>
Result<T> Unsupported() {
    return Result<T>::Failure({Error::Code::UNSUPPORTED, "AV backend unavailable on this target"});
}

#if XOS_AV_HAS_ASYNC
/**
 * @brief Preserve future-based callers without scheduling work.
 * @tparam T Normal operation payload.
 * @param outcome Completed result, including any open notifications.
 * @return Immediately ready future.
 */
template <class T>
std::future<Result<T>> Ready(Result<T>&& outcome) {
    std::promise<Result<T>> completion;
    completion.set_value(std::move(outcome));
    return completion.get_future();
}
#endif

}  // namespace XOS::AV::Detail

#endif

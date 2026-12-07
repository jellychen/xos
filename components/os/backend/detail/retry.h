/**
 * @file retry.h
 * @brief Shares EINTR handling for restartable native operations.
 */

#ifndef NXR_OS_BACKEND_DETAIL_RETRY_H
#define NXR_OS_BACKEND_DETAIL_RETRY_H

#include <cerrno>

namespace XOS::OS::Detail {

/**
 * @brief Restart a syscall that failed before completing due to a signal.
 * @tparam Operation Non-throwing syscall returning a negative value on failure.
 * @param operation Restartable operation. Close is excluded.
 * @return Native syscall result.
 */
template <class Operation>
auto RetryInterrupted(Operation&& operation) noexcept {
    auto result = operation();
    while (result < 0 && errno == EINTR) {
        result = operation();
    }
    return result;
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_DETAIL_RETRY_H

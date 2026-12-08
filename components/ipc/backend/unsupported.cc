/**
 * @file unsupported.cc
 * @brief Exposes explicit unsupported results on targets without a local transport.
 */

#include "target.h"

#if !defined(XOS_IPC_BACKEND_WINDOWS) && !defined(XOS_IPC_BACKEND_POSIX)

#include "native-listener.h"

namespace XOS::Ipc {

/**
 * @brief Reports that this target has no native IPC backend.
 * @return False.
 */
bool IsSupported() noexcept {
    return false;
}

namespace Detail {

/**
 * @brief Supplies a wait hook for the unsupported backend. No connection error is retryable.
 * @param retryAt Unused absolute time.
 */
void WaitBeforeConnectRetry([[maybe_unused]] Common::Deadline retryAt) {
}

/**
 * @brief Reports that this build cannot open local channels.
 * @param endpoint Unused local address.
 * @param deadline Unused time limit.
 * @return operation_not_supported on this target.
 */
Result<std::unique_ptr<NativeChannel>> ConnectNative(
    [[maybe_unused]] const Endpoint& endpoint,
    [[maybe_unused]] IoDeadline      deadline) {
    return Result<std::unique_ptr<NativeChannel>>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Reports that this build cannot publish a listener.
 * @param endpoint Unused local address.
 * @return operation_not_supported on this target.
 */
Result<std::unique_ptr<NativeListener>> BindNative([[maybe_unused]] const Endpoint& endpoint) {
    return Result<std::unique_ptr<NativeListener>>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace Detail
}  // namespace XOS::Ipc

#endif  // No native backend

/**
 * @file process.cc
 * @brief Provides the process API on systems without a native child launcher.
 */

#include "../../process-state.h"

#if !defined(COMMON_PORTABLE) && (defined(__unix__) || defined(__APPLE__))
#include <unistd.h>
#endif

namespace XOS::Common::Detail {

/**
 * @brief Report that generic launch is not available on this platform.
 * @return Operation-not-supported error.
 */
std::error_code CheckProcessLaunch() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Reject shell selection on hosts without a native child launcher.
 * @return Unsupported-operation error.
 */
Result<std::filesystem::path, std::error_code> ProcessShellExecutable() {
    return Result<std::filesystem::path, std::error_code>::Failure(CheckProcessLaunch());
}

/**
 * @brief Reject an unavailable child launch.
 * @param state Unused child state.
 * @param executable Unused target path.
 * @param arguments Unused child arguments.
 * @param settings Unused child configuration.
 * @return Operation-not-supported error.
 */
std::error_code LaunchNative(
    ProcessState& /*state*/,
    const std::filesystem::path& /*executable*/,
    std::span<const std::string_view> /*arguments*/,
    const ProcessLaunchSettings* /*settings*/) {
    return CheckProcessLaunch();
}

/**
 * @brief Reject a native wait on platforms without a launcher.
 * @param state Unused child state.
 * @param deadline Unused wait deadline.
 * @return Operation-not-supported error.
 */
ProcessExitResult WaitNative(
    ProcessState& /*state*/,
    std::optional<Deadline> /*deadline*/) noexcept {
    return ProcessExitResult::Failure(CheckProcessLaunch());
}

/**
 * @brief Reject a native termination request on unsupported platforms.
 * @param state Unused child state.
 * @param force Unused termination mode.
 * @return Operation-not-supported error.
 */
std::error_code TerminateNative(const ProcessState& /*state*/, bool /*force*/) noexcept {
    return CheckProcessLaunch();
}

/**
 * @brief Release a state without native resources.
 * @param state Unused child state.
 */
void DetachNative(std::unique_ptr<ProcessState> /*state*/) noexcept {
}

/**
 * @brief Read the POSIX process identifier, including on Apple mobile hosts.
 * @return Current PID or zero on a host without a native identifier.
 */
Process::Id CurrentNativeProcessId() noexcept {
#if !defined(COMMON_PORTABLE) && (defined(__unix__) || defined(__APPLE__))
    return static_cast<Process::Id>(getpid());
#else
    return 0;
#endif
}

}  // namespace XOS::Common::Detail

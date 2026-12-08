/**
 * @file readiness.cc
 * @brief Uses Linux process descriptors for readiness and PID-safe signaling.
 */

#include "../posix/native-child.h"
#include "../../process-state.h"

#include <cerrno>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace XOS::Common::Detail {

/**
 * @brief Obtain the stable kernel handle for a Linux child, when the kernel permits it.
 * @param child PID returned by native launch and still owned by the parent.
 * @return Close-on-exec descriptor, or -1 for the waitpid fallback.
 */
int OpenProcessReadiness(pid_t child) noexcept {
#if defined(__linux__) && defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    return static_cast<int>(syscall(SYS_pidfd_open, child, 0));
#else
    static_cast<void>(child);
    return -1;
#endif
}

/**
 * @brief Signal the owned child through its process descriptor or PID.
 * @param state Child still owned by this process.
 * @param force True for SIGKILL, false for SIGTERM.
 * @return Empty status on acceptance or a native error.
 */
std::error_code TerminateNative(const ProcessState& state, bool force) noexcept {
    const int signal = force ? SIGKILL : SIGTERM;
#if defined(__linux__) && defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    if (state.readiness_fd_ >= 0) {
        const auto result = syscall(SYS_pidfd_send_signal, state.readiness_fd_, signal, nullptr, 0);
        if (result == 0) {
            return {};
        }
        return errno == ENOSYS ? std::make_error_code(std::errc::operation_not_supported)
                               : std::error_code(errno, std::generic_category());
    }
#endif
    const auto result = kill(static_cast<pid_t>(state.id_), signal);
    return result == 0 ? std::error_code{} : std::error_code(errno, std::generic_category());
}

}  // namespace XOS::Common::Detail

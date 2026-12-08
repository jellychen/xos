/**
 * @file readiness.cc
 * @brief Implements the portable waitpid fallback used without Linux process descriptors.
 */

#include "native-child.h"
#include "../../process-state.h"

#include <cerrno>
#include <signal.h>

namespace XOS::Common::Detail {

/**
 * @brief Select waitpid polling when no native readiness descriptor is available.
 * @param child Child PID, unused by the polling fallback.
 * @return Minus one to select the polling fallback.
 */
int OpenProcessReadiness([[maybe_unused]] pid_t child) noexcept {
    return -1;
}

/**
 * @brief Signal the PID whose wait status is still owned.
 * @param state State of the owned child.
 * @param force True for SIGKILL, false for SIGTERM.
 * @return Empty status on success or a native error.
 */
std::error_code TerminateNative(const ProcessState& state, bool force) noexcept {
    const auto result = kill(static_cast<pid_t>(state.id_), force ? SIGKILL : SIGTERM);
    return result == 0 ? std::error_code{} : std::error_code(errno, std::generic_category());
}

}  // namespace XOS::Common::Detail

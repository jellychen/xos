/**
 * @file resources.h
 * @brief Resource accounting for the process currently installed on the foreground owner.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_RESOURCES_H
#define MINIOS_PROCESS_FOREGROUND_RESOURCES_H

#include "process/resource-limits.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Borrows the selected process's limits during a serialized system call.
 * @return Reference valid until a different process is installed.
 */
[[nodiscard]] const ResourceLimits& ForegroundLimits() noexcept;

/**
 * @brief Returns the first number unavailable to newly allocated descriptors.
 * @return Current soft limit bounded by the sparse descriptor table capacity.
 */
[[nodiscard]] inline unsigned ForegroundDescriptorLimit() noexcept {
    return static_cast<unsigned>(ForegroundLimits().descriptors_.rlim_cur);
}

#if MINIOS_MODULE_mqueue
/**
 * @brief Identifies a queue creator independently of PID reuse at monitor launch.
 * @return Nonzero process generation, preserved on exec.
 */
[[nodiscard]] unsigned ForegroundChargeId() noexcept;
#endif

}  // namespace XOS::MiniOS::Detail

#endif

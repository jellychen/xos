/**
 * @file affinity.cc
 * @brief Reports the absence of a process CPU mask on hosts without hard affinity.
 */

#include "../../me.h"

namespace XOS::Me {

/**
 * @brief Reads the process affinity mask. Linux addresses the thread group leader.
 * @return Owned CPU indices, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<CpuSet> GetCpuAffinity() {
    return std::nullopt;
}

/**
 * @brief Requests CPU affinity for the process or Linux thread group leader.
 * @param cpus Borrowed nonempty list of logical CPU indices.
 * @return True on success, false on rejection or lack of platform support.
 */
[[nodiscard]] bool SetCpuAffinity(std::span<const unsigned> cpus) noexcept {
    (void)cpus;
    return false;
}

}  // namespace XOS::Me

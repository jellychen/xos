/**
 * @file restrictions.h
 * @brief Describes reported isolation policies. Absent fields are unknown.
 */

#ifndef XOS_ME_RESTRICTIONS_H
#define XOS_ME_RESTRICTIONS_H

#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Me {

/**
 * @brief Describes reported isolation policies. Absent fields are unknown.
 */
struct Restrictions {
    /**
     * @brief Apple App Sandbox entitlement, Windows AppContainer or FreeBSD jail membership.
     */
    std::optional<bool> sandboxed_;

    /**
     * @brief Whether Windows assigned this process to a job.
     */
    std::optional<bool> in_job_;

    /**
     * @brief Linux seccomp mode of the process leader, 0 off, 1 strict, 2 filter.
     */
    std::optional<unsigned> seccomp_mode_;

    /**
     * @brief Whether Linux forbids gaining privileges on exec.
     */
    std::optional<bool> no_new_privileges_;

    /**
     * @brief Linux unified control group path in the current namespace.
     */
    std::optional<std::string> control_group_;

    /**
     * @brief Finite cgroup or Windows job memory ceiling in bytes.
     */
    std::optional<std::uint64_t> memory_limit_bytes_;

    /**
     * @brief Remaining dirty memory budget reported for an Apple mobile app.
     */
    std::optional<std::uint64_t> available_memory_bytes_;

    /**
     * @brief Finite Linux CPU bandwidth limit in units of one logical CPU.
     */
    std::optional<double> cpu_quota_;
};

}  // namespace XOS::Me

#endif  // XOS_ME_RESTRICTIONS_H

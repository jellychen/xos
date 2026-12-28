/**
 * @file resource-limit.h
 * @brief Names process resource limits and their native units.
 */

#ifndef XOS_ME_RESOURCE_LIMIT_H
#define XOS_ME_RESOURCE_LIMIT_H

#include <cstdint>
#include <optional>

namespace XOS::Me {

/**
 * @brief Selects a soft and hard process limit.
 */
enum class Resource {
    /**
     * @brief Maximum open file descriptor number plus one.
     */
    OPEN_FILES,

    /**
     * @brief Maximum virtual address space in bytes.
     */
    ADDRESS_SPACE,

    /**
     * @brief Resident memory limit in bytes where enforced.
     */
    RESIDENT_MEMORY,

    /**
     * @brief Data segment limit in bytes.
     */
    DATA,

    /**
     * @brief Stack size limit in bytes.
     */
    STACK,

    /**
     * @brief Maximum core file size in bytes.
     */
    CORE,

    /**
     * @brief Maximum output file size in bytes.
     */
    FILE_SIZE,

    /**
     * @brief Allowed CPU time in seconds.
     */
    CPU_TIME,
};

/**
 * @brief Holds a resource limit pair. A missing bound means unlimited.
 */
struct ResourceLimit {
    /**
     * @brief Current limit in the selected resource units.
     */
    std::optional<std::uint64_t> soft_;

    /**
     * @brief Ceiling for unprivileged changes in the same units.
     */
    std::optional<std::uint64_t> hard_;
};

}  // namespace XOS::Me

#endif  // XOS_ME_RESOURCE_LIMIT_H

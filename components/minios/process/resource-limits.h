/**
 * @file resource-limits.h
 * @brief Inherited process limits with exclusive soft and hard bounds.
 */

#ifndef MINIOS_PROCESS_RESOURCE_LIMITS_H
#define MINIOS_PROCESS_RESOURCE_LIMITS_H

#include "abi/syscall.h"
#include "process/descriptor.h"
#include "user/include/sys/resource.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Limits are shared by threads, copied on fork and preserved by exec.
 */
struct ResourceLimits {
    /**
     * @brief Limits on open descriptor numbers.
     */
    rlimit descriptors_;

    /**
     * @brief Maximum file length in bytes.
     */
    rlimit file_size_;

    /**
     * @brief Maximum mapped virtual address space in bytes.
     */
    rlimit address_space_;

    /**
     * @brief CPU time limits in seconds.
     */
    rlimit cpu_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Data segment limits in bytes.
     */
    rlimit data_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Thread stack limits in bytes.
     */
    rlimit stack_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Core dump size limits in bytes.
     */
    rlimit core_{0, RLIM_INFINITY};

    /**
     * @brief Resident memory limits in bytes.
     */
    rlimit rss_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Limits on concurrent processes.
     */
    rlimit nproc_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Limits on locked memory in bytes.
     */
    rlimit memlock_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Limits on outstanding file locks.
     */
    rlimit locks_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Limits on queued signals.
     */
    rlimit sigpending_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Limits on message queue storage in bytes.
     */
    rlimit msgqueue_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Scheduling priority adjustment ceiling.
     */
    rlimit nice_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Real-time scheduling priority ceiling.
     */
    rlimit rtprio_{RLIM_INFINITY, RLIM_INFINITY};

    /**
     * @brief Real-time CPU limits in microseconds.
     */
    rlimit rttime_{RLIM_INFINITY, RLIM_INFINITY};

    using Member = rlimit ResourceLimits::*;

    /**
     * @brief Selects a supported resource for an exchange or a read-only query.
     * @return The requested bound, or null for an unsupported resource.
     */
    [[nodiscard]] static Member Find(uint64_t resource) noexcept {
        switch (resource) {
        case RLIMIT_NOFILE:     return &ResourceLimits::descriptors_;
        case RLIMIT_AS:         return &ResourceLimits::address_space_;
        case RLIMIT_FSIZE:      return &ResourceLimits::file_size_;
        case RLIMIT_CPU:        return &ResourceLimits::cpu_;
        case RLIMIT_DATA:       return &ResourceLimits::data_;
        case RLIMIT_STACK:      return &ResourceLimits::stack_;
        case RLIMIT_CORE:       return &ResourceLimits::core_;
        case RLIMIT_RSS:        return &ResourceLimits::rss_;
        case RLIMIT_NPROC:      return &ResourceLimits::nproc_;
        case RLIMIT_MEMLOCK:    return &ResourceLimits::memlock_;
        case RLIMIT_LOCKS:      return &ResourceLimits::locks_;
        case RLIMIT_SIGPENDING: return &ResourceLimits::sigpending_;
        case RLIMIT_MSGQUEUE:   return &ResourceLimits::msgqueue_;
        case RLIMIT_NICE:       return &ResourceLimits::nice_;
        case RLIMIT_RTPRIO:     return &ResourceLimits::rtprio_;
        case RLIMIT_RTTIME:     return &ResourceLimits::rttime_;
        default:                return nullptr;
        }
    }
};

/**
 * @brief Initial per-process limits. Physical memory and filesystem bounds still apply.
 */
constexpr ResourceLimits kInitialLimits{
    {kDefaultDescriptors, kDescriptorCount},
    {      RLIM_INFINITY,    RLIM_INFINITY},
    {      RLIM_INFINITY,    RLIM_INFINITY}
};

/**
 * @brief Checks both bounds before the caller copies out or commits any changes.
 * @param previous Inherited bounds of the selected resource.
 * @param value New soft and hard limits.
 * @return Zero on success or the negative ABI error for the invalid change.
 */
[[nodiscard]] inline int ValidateLimit(const rlimit& previous, const rlimit& value) noexcept {
    if (value.rlim_cur > value.rlim_max) {
        return -Abi::kInvalid;
    }
    return value.rlim_max > previous.rlim_max ? -Abi::kPermission : 0;
}

/**
 * @brief Queries or updates a target limit using buffers in the caller.
 */
int ChangeResourceLimit(Process& caller, Process& target, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif

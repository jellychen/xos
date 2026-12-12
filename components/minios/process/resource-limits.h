/**
 * @file resource-limits.h
 * @brief Inherited process limits with exclusive soft and hard bounds.
 */
#ifndef MINIOS_PROCESS_RESOURCE_LIMITS_H
#define MINIOS_PROCESS_RESOURCE_LIMITS_H

#include "process/descriptor.h"
#include "user/include/sys/resource.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Limits are shared by threads, copied on fork and preserved by exec.
 */
struct ResourceLimits {
    rlimit descriptors_;
    rlimit file_size_;
    rlimit address_space_;

    /**
     * @brief Selects a supported resource for a read-only query.
     * @return The requested bound, or null for an unsupported resource.
     */
    [[nodiscard]] const rlimit* Find(uint64_t resource) const noexcept {
        switch (resource) {
        case RLIMIT_NOFILE: return &descriptors_;
        case RLIMIT_AS:     return &address_space_;
        case RLIMIT_FSIZE:  return &file_size_;
        default:            return nullptr;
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
 * @brief Queries or updates a supported limit on the calling process.
 */
int ChangeResourceLimit(Process& process, const uint64_t* args) noexcept;

}  // namespace XOS::MiniOS::Detail
#endif

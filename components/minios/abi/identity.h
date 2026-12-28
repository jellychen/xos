/**
 * @file identity.h
 * @brief One kernel identity for native applications and the AArch64 compatibility ABI.
 */

#ifndef MINIOS_ABI_IDENTITY_H
#define MINIOS_ABI_IDENTITY_H

#include "user/include/sys/utsname.h"

#include <stddef.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief The native record is the prefix of the six-field compatibility record.
 */
struct SystemIdentity {
    /**
     * @brief The native syscall copies only this prefix into user memory.
     */
    utsname native_;

    /**
     * @brief Empty network domain in the compatibility record.
     */
    char domain_[65];
};

/**
 * @brief Read-only boot identity with all unused bytes cleared.
 */
inline constexpr SystemIdentity kSystemIdentity{
    {"MiniOS", "minios", "0.1", "MiniOS", MINIOS_MACHINE_NAME},
    {}
};

static_assert(sizeof(utsname) == 5 * 65 && sizeof(SystemIdentity) == 6 * 65);

/**
 * @brief Limits a host-name copy to the actual string including its terminator.
 * @param capacity Number of bytes available to the caller.
 * @return Number of bytes to validate and write.
 */
[[nodiscard]] constexpr size_t HostNameBytes(size_t capacity) noexcept {
    constexpr size_t length = __builtin_strlen(kSystemIdentity.native_.nodename) + 1;
    return capacity < length ? capacity : length;
}

}  // namespace XOS::MiniOS::Abi

#endif

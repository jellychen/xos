/**
 * @file identity.h
 * @brief Provides process identity and system identification queries.
 */

#ifndef NXR_OS_IDENTITY_H
#define NXR_OS_IDENTITY_H

#include "platform-info.h"
#include "result.h"
#include "user-info.h"

#include <cstdint>
#include <vector>

namespace XOS::OS {

/**
 * @brief Read the account running this process and its available profile information.
 * @return An owned account snapshot, a native identity error, or unsupported.
 * @details The profile belongs to the POSIX real UID or the Windows process token.
 *          Profile fields may be absent when the account directory or profile is unavailable.
 *          Looking up account names can involve the system's configured directory service.
 */
[[nodiscard]] Result<UserInfo> GetCurrentUser();

/**
 * @brief Get the real user ID of the process (Python os.getuid).
 * @return User ID or unsupported.
 */
[[nodiscard]] Result<std::uint64_t> GetUid() noexcept;

/**
 * @brief Get the effective user ID of the process (Python os.geteuid).
 * @return Effective user ID or unsupported.
 */
[[nodiscard]] Result<std::uint64_t> GetEuid() noexcept;

/**
 * @brief Get the real group ID of the process (Python os.getgid).
 * @return Group ID or unsupported.
 */
[[nodiscard]] Result<std::uint64_t> GetGid() noexcept;

/**
 * @brief Get the effective group ID of the process (Python os.getegid).
 * @return Effective group ID or unsupported.
 */
[[nodiscard]] Result<std::uint64_t> GetEgid() noexcept;

/**
 * @brief Read supplementary group memberships (Python os.getgroups).
 * @return Owned group IDs or an error.
 */
[[nodiscard]] Result<std::vector<std::uint64_t>> GetGroups();

/**
 * @brief Read the current process group ID (Python os.getpgrp).
 * @return Group ID or unsupported.
 */
[[nodiscard]] Result<std::int64_t> GetPgrp() noexcept;

/**
 * @brief Read the active kernel and machine identifiers (Python os.uname).
 * @return Owned identifiers or an error.
 */
[[nodiscard]] Result<PlatformInfo> Uname();

}  // namespace XOS::OS

#endif  // NXR_OS_IDENTITY_H

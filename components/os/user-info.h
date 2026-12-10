/**
 * @file user-info.h
 * @brief Holds the current process account's identity and available profile fields.
 */

#ifndef NXR_OS_USER_INFO_H
#define NXR_OS_USER_INFO_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace XOS::OS {

/**
 * @brief Owned account snapshot. Empty optionals mean the OS did not supply the field.
 * @details Windows text is UTF-8. POSIX strings preserve the native account database bytes.
 */
struct UserInfo {
    /**
     * @brief Account login name, display name, configured home directory, and login shell.
     */
    std::optional<std::string> name_;
    std::optional<std::string> display_name_;
    std::optional<std::string> home_directory_;
    std::optional<std::string> shell_;

    /**
     * @brief Windows account SID and the domain or computer that issued the account.
     */
    std::optional<std::string> sid_;
    std::optional<std::string> domain_;

    /**
     * @brief POSIX real and effective user and group IDs of the calling process.
     */
    std::optional<std::uint64_t> uid_;
    std::optional<std::uint64_t> effective_uid_;
    std::optional<std::uint64_t> gid_;
    std::optional<std::uint64_t> effective_gid_;

    /**
     * @brief POSIX supplementary group IDs, or empty optional if unavailable.
     */
    std::optional<std::vector<std::uint64_t>> supplementary_groups_;
};

}  // namespace XOS::OS

#endif  // NXR_OS_USER_INFO_H

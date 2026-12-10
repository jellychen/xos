/**
 * @file current-user.cc
 * @brief Reads the current POSIX account, with an unsupported fallback for restricted runtimes.
 */

#include "../identity.h"
#include "detail/result.h"

#ifdef NXR_OS_HAS_POSIX
#include <unistd.h>
#endif

#if defined(NXR_OS_HAS_POSIX) && __has_include(<pwd.h>) && \
    (!defined(__ANDROID__) || !defined(__ANDROID_API__) || __ANDROID_API__ >= 21 || \
     (!defined(__LP64__) && __ANDROID_API__ >= 12))
#define NXR_OS_HAS_ACCOUNT_DATABASE
#include <array>
#include <pwd.h>
#include <span>
#include <string_view>
#endif

namespace XOS::OS {
#ifdef NXR_OS_HAS_ACCOUNT_DATABASE
namespace {

/**
 * @brief Copy the optional profile fields supplied by the account database.
 * @tparam Record Native account record type, which may omit non-POSIX fields.
 * @param record Native account record whose lookup buffer is still alive.
 * @param user Account snapshot to enrich.
 */
template <class Record>
void ReadProfile(const Record& record, UserInfo& user) {
    if (record.pw_name && *record.pw_name) {
        user.name_ = record.pw_name;
    }
    if (record.pw_dir && *record.pw_dir) {
        user.home_directory_ = record.pw_dir;
    }
    if (record.pw_shell && *record.pw_shell) {
        user.shell_ = record.pw_shell;
    }
#ifndef __ANDROID__
    if constexpr (requires { record.pw_gecos; }) {
        // Only the first GECOS field is the display name.
        if (record.pw_gecos) {
            const std::string_view gecos(record.pw_gecos);
            const auto             name = gecos.substr(0, gecos.find(','));
            if (!name.empty()) {
                user.display_name_ = name;
            }
        }
    }
#endif
}

/**
 * @brief Look up profile fields for the kernel's real user ID without borrowing shared storage.
 * @param uid Native real user ID.
 * @param user Account snapshot to enrich.
 */
void ReadAccount(uid_t uid, UserInfo& user) {
    // Most local records fit on the stack. Bound retries for unusually large directory records.
    constexpr std::size_t  kMaxBuffer = 1024 * 1024;
    std::array<char, 1024> local;
    std::vector<char>      storage;
    std::span<char>        buffer(local);
    for (;;) {
        passwd     record{};
        passwd*    entry  = nullptr;
        const auto result = getpwuid_r(uid, &record, buffer.data(), buffer.size(), &entry);
        if (result == 0 && entry) {
            ReadProfile(*entry, user);
            return;
        }
        if (result != ERANGE || buffer.size() == kMaxBuffer) {
            return;
        }
        storage.resize(buffer.size() * 2);
        buffer = storage;
    }
}

}  // namespace
#endif

/**
 * @brief Read the POSIX process credentials and any available account profile.
 * @return Account snapshot or unsupported when the runtime has no native account provider.
 */
Result<UserInfo> GetCurrentUser() {
#ifdef NXR_OS_HAS_POSIX
    const auto uid = getuid();
    UserInfo   user;
    user.uid_           = uid;
    user.effective_uid_ = geteuid();
    user.gid_           = getgid();
    user.effective_gid_ = getegid();
    if (auto groups = GetGroups()) {
        user.supplementary_groups_ = std::move(groups).GetValue();
    }
#ifdef NXR_OS_HAS_ACCOUNT_DATABASE
    ReadAccount(uid, user);
#endif
    return Result<UserInfo>::Success(std::move(user));
#else
    return Detail::Unsupported<UserInfo>();
#endif
}

}  // namespace XOS::OS

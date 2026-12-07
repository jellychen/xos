/**
 * @file identity.cc
 * @brief Queries native POSIX users, groups and system identification.
 */

#include "../../identity.h"
#include "result.h"

#ifdef NXR_OS_HAS_POSIX
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace XOS::OS {

/**
 * @brief Query the real user ID.
 * @return Numeric identifier or unsupported.
 */
Result<std::uint64_t> GetUid() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::uint64_t>::Success(::getuid());
#else
    return Detail::Unsupported<std::uint64_t>();
#endif
}

/**
 * @brief Query the effective user ID.
 * @return Numeric identifier or unsupported.
 */
Result<std::uint64_t> GetEuid() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::uint64_t>::Success(::geteuid());
#else
    return Detail::Unsupported<std::uint64_t>();
#endif
}

/**
 * @brief Query the real group ID.
 * @return Numeric identifier or unsupported.
 */
Result<std::uint64_t> GetGid() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::uint64_t>::Success(::getgid());
#else
    return Detail::Unsupported<std::uint64_t>();
#endif
}

/**
 * @brief Query the effective group ID.
 * @return Numeric identifier or unsupported.
 */
Result<std::uint64_t> GetEgid() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::uint64_t>::Success(::getegid());
#else
    return Detail::Unsupported<std::uint64_t>();
#endif
}

/**
 * @brief Query the process group ID.
 * @return Numeric identifier or unsupported.
 */
Result<std::int64_t> GetPgrp() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::int64_t>::Success(::getpgrp());
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

/**
 * @brief Query the supplementary group IDs from the active process credentials.
 * @return Owned group IDs or a platform error.
 */
Result<std::vector<std::uint64_t>> GetGroups() {
#ifdef NXR_OS_HAS_POSIX
    using Return    = Result<std::vector<std::uint64_t>>;
    const int count = ::getgroups(0, nullptr);
    if (count < 0) {
        return Return::Failure(Detail::ErrnoError());
    }
    if (count == 0) {
        return Return::Success(std::vector<std::uint64_t>{});
    }

    // A concurrent credential change can increase the count between the two calls.
    std::vector<gid_t> groups(static_cast<std::size_t>(count));
    const int          copied = ::getgroups(count, groups.data());
    if (copied < 0) {
        return Return::Failure(Detail::ErrnoError());
    }
    return Return::Success(std::vector<std::uint64_t>(groups.begin(), groups.begin() + copied));
#else
    return Detail::Unsupported<std::vector<std::uint64_t>>();
#endif
}

/**
 * @brief Copy the current kernel's system identification into owned strings.
 * @return System identification or an error.
 */
Result<PlatformInfo> Uname() {
#ifdef NXR_OS_HAS_POSIX
    struct utsname info{};
    if (::uname(&info) < 0) {
        return Result<PlatformInfo>::Failure(Detail::ErrnoError());
    }
    return Result<PlatformInfo>::Success(
        PlatformInfo{info.sysname, info.nodename, info.release, info.version, info.machine});
#else
    return Detail::Unsupported<PlatformInfo>();
#endif
}

}  // namespace XOS::OS

/**
 * @file identity.cc
 * @brief Queries native POSIX users, groups and system identification.
 */

#include "../../identity.h"
#include "result.h"

#ifdef NXR_OS_HAS_POSIX
#include <array>
#include <span>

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
    using Return = Result<std::vector<std::uint64_t>>;
    std::array<gid_t, 32> local;
    std::vector<gid_t>    storage;
    std::span<gid_t>      groups(local);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const int count = ::getgroups(static_cast<int>(groups.size()), groups.data());
        if (count >= 0 && static_cast<std::size_t>(count) <= groups.size()) {
            return Return::Success(
                std::vector<std::uint64_t>(groups.begin(), groups.begin() + count));
        }
        if (count < 0 && errno != EINVAL) {
            return Return::Failure(Detail::ErrnoError());
        }
        /*
         * Another thread may change the group list between the size query and the next read.
         * A zero size is already a complete snapshot. Otherwise retry with the reported size.
         */
        const int needed = ::getgroups(0, nullptr);
        if (needed < 0) {
            return Return::Failure(Detail::ErrnoError());
        }
        if (needed == 0) {
            return Return::Success(std::vector<std::uint64_t>{});
        }
        if (static_cast<std::size_t>(needed) <= local.size()) {
            groups = std::span(local).first(static_cast<std::size_t>(needed));
        } else {
            storage.resize(static_cast<std::size_t>(needed));
            groups = storage;
        }
    }
    return Return::Failure(std::make_error_code(std::errc::resource_unavailable_try_again));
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

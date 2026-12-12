/**
 * @file metadata.cc
 * @brief Copies permissions and native timestamps without copying file data.
 */

#include "../large-file-offsets.h"
#include "../posix-support.h"

#include "shutil.h"
#include "detail.h"
#include "../util.h"
#include "../../functional/scope-exit.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <cerrno>

#ifdef _WIN32
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_FILES)
#include <fcntl.h>
#include <sys/stat.h>
#if defined(__linux__) && !defined(__OHOS__)
#include <sys/xattr.h>
#endif
#endif

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;

/**
 * @brief Read and set the mode and optionally timestamps in host units.
 * @param from Source entry.
 * @param to Destination entry.
 * @param follow Whether the final source and destination links should be followed.
 * @param times Whether to copy timestamps and other available metadata.
 * @return Empty code on success or a native metadata error.
 */
std::error_code
CopyMetadata(const NativePath& from, const NativePath& to, bool follow, bool times) {
#ifdef _WIN32
    if (times) {
        const DWORD flags =
            FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT);
        constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        const auto      source = CreateFileW(
            from.c_str(), FILE_READ_ATTRIBUTES, kShare, nullptr, OPEN_EXISTING, flags, nullptr);
        if (source == INVALID_HANDLE_VALUE) {
            return Path::Detail::WinError(GetLastError());
        }
        const ScopeExit closeSource([source]() noexcept { CloseHandle(source); });
        FILETIME        access{}, modified{};
        if (!GetFileTime(source, nullptr, &access, &modified)) {
            return Path::Detail::WinError(GetLastError());
        }
        const auto destination = CreateFileW(
            to.c_str(), FILE_WRITE_ATTRIBUTES, kShare, nullptr, OPEN_EXISTING, flags, nullptr);
        if (destination == INVALID_HANDLE_VALUE) {
            return Path::Detail::WinError(GetLastError());
        }
        const ScopeExit closeDestination([destination]() noexcept { CloseHandle(destination); });
        if (!SetFileTime(destination, nullptr, &access, &modified)) {
            return Path::Detail::WinError(GetLastError());
        }
    }
    if (!follow) {
        return {};
    }
    std::error_code error;
    const auto      status = std::filesystem::status(from, error);
    if (!error) {
        std::filesystem::permissions(to, status.permissions(), error);
    }
    return error;
#elif defined(COMMON_HAS_POSIX_FILES)
    struct stat info{};
    if ((follow ? ::stat(from.c_str(), &info) : ::lstat(from.c_str(), &info)) != 0) {
        return {errno, std::generic_category()};
    }
    if (times) {
#if !defined(AT_FDCWD) || !defined(AT_SYMLINK_NOFOLLOW)
        return std::make_error_code(std::errc::operation_not_supported);
#else
#if defined(__APPLE__) || defined(__NetBSD__)
        const timespec values[]{info.st_atimespec, info.st_mtimespec};
#else
        const timespec values[]{info.st_atim, info.st_mtim};
#endif
        if (::utimensat(AT_FDCWD, to.c_str(), values, follow ? 0 : AT_SYMLINK_NOFOLLOW) != 0 &&
            (follow || (errno != ENOTSUP && errno != ENOSYS))) {
            return {errno, std::generic_category()};
        }
#endif
#if defined(__linux__) && !defined(__OHOS__)
        // Some filesystems and security namespaces disallow reading or setting attributes.
        // Copy available values before making the destination read-only.
        const auto list   = follow ? ::listxattr : ::llistxattr;
        const auto get    = follow ? ::getxattr : ::lgetxattr;
        const auto set    = follow ? ::setxattr : ::lsetxattr;
        const auto length = list(from.c_str(), nullptr, 0);
        if (length > 0) {
            std::string names(static_cast<std::size_t>(length), '\0');
            const auto  read      = list(from.c_str(), names.data(), names.size());
            auto        remaining = names.size();
            if (read > 0) {
                remaining        = static_cast<std::size_t>(read);
                const char* name = names.data();
                while (remaining) {
                    const auto count = std::char_traits<char>::length(name) + 1;
                    const auto size  = get(from.c_str(), name, nullptr, 0);
                    if (size >= 0) {
                        std::vector<char> value(static_cast<std::size_t>(size));
                        const auto actual = get(from.c_str(), name, value.data(), value.size());
                        if (actual >= 0 && static_cast<std::size_t>(actual) <= value.size()) {
                            static_cast<void>(set(to.c_str(), name, value.data(), actual, 0));
                        }
                    }
                    name += count;
                    remaining -= count;
                }
            }
        }
#endif
    }
    constexpr mode_t kModeBits = 07777;
    if (follow && ::chmod(to.c_str(), info.st_mode & kModeBits) != 0) {
        return {errno, std::generic_category()};
    }
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__)
    if (times && follow && ::chflags(to.c_str(), info.st_flags) != 0 && errno != ENOTSUP &&
        errno != EINVAL && errno != EPERM) {
        return {errno, std::generic_category()};
    }
#endif
    return {};
#else
    static_cast<void>(from);
    static_cast<void>(to);
    static_cast<void>(follow);
    static_cast<void>(times);
    return Error(std::errc::operation_not_supported);
#endif
}

/**
 * @brief Convert input paths, determine the shared link policy and apply metadata.
 * @param source Borrowed source.
 * @param destination Borrowed destination.
 * @param followSymlinks User preference for treating both links as entries.
 * @param times Whether to copy timestamps as well as permissions.
 * @return Empty code on success or an error.
 */
std::error_code
CopyMetadata(Path::PathView source, Path::PathView destination, bool followSymlinks, bool times) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  sourceStorage;
        NativePath  targetStorage;
        const auto& from = Path::Detail::BorrowNative(source, sourceStorage);
        const auto& to   = Path::Detail::BorrowNative(destination, targetStorage);
        if (!IsValidFilePath(from) || !IsValidFilePath(to)) {
            return Error(std::errc::invalid_argument);
        }
        const bool follow = followSymlinks || !Path::IsLink(from) || !Path::IsLink(to);
        return CopyMetadata(from, to, follow, times);
    } catch (const std::filesystem::filesystem_error& error) {
        return error.code();
    }
}

}  // namespace

/**
 * @brief Transfer available mode bits.
 * @param source Source path.
 * @param destination Destination path.
 * @param followSymlinks Whether to follow the final link.
 * @return Empty code or a filesystem error.
 */
std::error_code CopyMode(Path::PathView source, Path::PathView destination, bool followSymlinks) {
    return CopyMetadata(source, destination, followSymlinks, false);
}

/**
 * @brief Transfer mode, timestamps and supported filesystem metadata.
 * @param source Source path.
 * @param destination Destination path.
 * @param followSymlinks Whether to follow the final link.
 * @return Empty code or a filesystem error.
 */
std::error_code CopyStat(Path::PathView source, Path::PathView destination, bool followSymlinks) {
    return CopyMetadata(source, destination, followSymlinks, true);
}

}  // namespace XOS::Common::Shutil

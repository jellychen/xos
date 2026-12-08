/**
 * @file metadata.cc
 * @brief Implements native file metadata and permission operations.
 */

#include "../../metadata.h"
#include "../../directory-descriptor.h"
#include "native-path.h"

#include <cstring>
#include <limits>
#include <utility>

#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
#include <sys/stat.h>
#endif
#ifdef NXR_OS_HAS_POSIX
#include <fcntl.h>
#include <unistd.h>
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
#include "../windows/crt-descriptor.h"

#include "common/functional/scope-exit.h"

#include <io.h>
#include <winioctl.h>
#endif

namespace XOS::OS {
namespace {

#ifdef NXR_OS_HAS_POSIX
/**
 * @brief Convert a native timespec to public epoch seconds and fractional nanoseconds.
 * @param time Native timestamp.
 * @return Timestamp with the native precision.
 */
FileTimestamp ConvertTime(const timespec& time) noexcept {
    return {static_cast<std::int64_t>(time.tv_sec), static_cast<std::uint32_t>(time.tv_nsec)};
}

/**
 * @brief Copy a POSIX stat record, accepting the names used by different libc variants.
 * @tparam NativeStat Native stat record type.
 * @param native Status record filled by the kernel.
 * @return Owned file metadata.
 */
template <class NativeStat>
FileStatus ConvertStatus(const NativeStat& native) noexcept {
    FileStatus status;
    status.mode_           = native.st_mode;
    status.device_         = native.st_dev;
    status.inode_          = native.st_ino;
    status.special_device_ = native.st_rdev;
    status.links_          = native.st_nlink;
    status.user_           = native.st_uid;
    status.group_          = native.st_gid;
    status.size_           = native.st_size;

    // libc implementations expose the subsecond timestamps using either of these spellings.
    if constexpr (requires { native.st_atim.tv_nsec; }) {
        status.accessed_ = ConvertTime(native.st_atim);
        status.modified_ = ConvertTime(native.st_mtim);
        status.changed_  = ConvertTime(native.st_ctim);
    } else if constexpr (requires { native.st_atimespec.tv_nsec; }) {
        status.accessed_ = ConvertTime(native.st_atimespec);
        status.modified_ = ConvertTime(native.st_mtimespec);
        status.changed_  = ConvertTime(native.st_ctimespec);
    } else {
        status.accessed_.seconds_ = native.st_atime;
        status.modified_.seconds_ = native.st_mtime;
        status.changed_.seconds_  = native.st_ctime;
    }

    return status;
}

/**
 * @brief Validate that an ownership argument fits in the corresponding native ID.
 * @tparam Id Native user or group ID type.
 * @param value Signed caller argument with minus one as the unchanged sentinel.
 * @return True if the supplied ID can be represented without using the sentinel value.
 */
template <class Id>
bool IsOwnershipArgument(std::int64_t value) noexcept {
    return value == -1 ||
           (std::in_range<Id>(value) && static_cast<Id>(value) != static_cast<Id>(-1));
}
#endif

#ifdef NXR_OS_HAS_WINDOWS_CRT
/**
 * @brief Convert a Win32 file time to normalized Unix seconds and nanoseconds.
 * @param ticks Count of 100 ns units since January 1601.
 * @return Timestamp with Win32 precision.
 */
FileTimestamp WindowsTime(std::uint64_t ticks) noexcept {
    constexpr std::uint64_t kTicksPerSecond = 10000000;
    constexpr std::int64_t  kEpochOffset    = 11644473600;
    return {
        static_cast<std::int64_t>(ticks / kTicksPerSecond) - kEpochOffset,
        static_cast<std::uint32_t>((ticks % kTicksPerSecond) * 100)};
}

/**
 * @brief Convert the two parts of a native FILETIME into the portable representation.
 * @param time Native timestamp.
 * @return Normalized Unix timestamp.
 */
FileTimestamp WindowsTime(const FILETIME& time) noexcept {
    return WindowsTime(
        (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime);
}

/**
 * @brief Query metadata and link identity from a native handle.
 * @param handle Borrowed handle for a file, directory, pipe or character device.
 * @return Owned status or a Win32 error.
 */
Result<FileStatus> WindowsStatus(HANDLE handle) {
    using Return    = Result<FileStatus>;
    const auto kind = GetFileType(handle);
    FileStatus status;
    if (kind == FILE_TYPE_CHAR || kind == FILE_TYPE_PIPE) {
        constexpr std::uint32_t kCharacter = 0020000;
        constexpr std::uint32_t kPipe      = 0010000;
        status.mode_                       = (kind == FILE_TYPE_CHAR ? kCharacter : kPipe) | 0666;
        status.links_                      = 1;
        return Return::Success(status);
    }

    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        return Return::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
    }
    const auto size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size > std::numeric_limits<std::int64_t>::max()) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }

    status.file_attributes_ = info.dwFileAttributes;
    status.device_          = info.dwVolumeSerialNumber;
    status.inode_    = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    status.links_    = info.nNumberOfLinks;
    status.size_     = static_cast<std::int64_t>(size);
    status.accessed_ = WindowsTime(info.ftLastAccessTime);
    status.modified_ = WindowsTime(info.ftLastWriteTime);
    status.changed_  = WindowsTime(info.ftCreationTime);

    FILE_BASIC_INFO basic{};
    if (GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic))) {
        status.changed_ = WindowsTime(static_cast<std::uint64_t>(basic.ChangeTime.QuadPart));
    }
    FILE_ID_INFO identifier{};
    if (GetFileInformationByHandleEx(handle, FileIdInfo, &identifier, sizeof(identifier))) {
        status.device_ = identifier.VolumeSerialNumber;
        std::memcpy(&status.inode_, identifier.FileId.Identifier, sizeof(status.inode_));
        std::memcpy(
            &status.inode_high_,
            identifier.FileId.Identifier + sizeof(status.inode_),
            sizeof(status.inode_high_));
    }
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        FILE_ATTRIBUTE_TAG_INFO tag{};
        if (GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag, sizeof(tag))) {
            status.reparse_tag_ = tag.ReparseTag;
        }
    }

    constexpr std::uint32_t kDirectory    = 0040000;
    constexpr std::uint32_t kRegular      = 0100000;
    constexpr std::uint32_t kSymbolicLink = 0120000;
    const bool              isDirectory   = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (status.reparse_tag_ == IO_REPARSE_TAG_SYMLINK) {
        status.mode_ = kSymbolicLink | 0777;
    } else {
        status.mode_ = (isDirectory ? kDirectory | 0111 : kRegular) | 0444;
        if (!(info.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) {
            status.mode_ |= 0222;
        }
    }
    return Return::Success(status);
}
#endif

}  // namespace

/**
 * @brief Query status with the requested final-link handling.
 * @param path Borrowed path.
 * @param followSymlinks Whether to resolve the final symbolic link.
 * @return File metadata or an error.
 */
Result<FileStatus> Stat(
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] bool                   followSymlinks) {
#ifdef NXR_OS_HAS_POSIX
    return Detail::WithPath<FileStatus>(path, [followSymlinks](const auto& native) {
        struct stat status{};
        const int   error =
            followSymlinks ? ::stat(native.c_str(), &status) : ::lstat(native.c_str(), &status);
        return error ? Result<FileStatus>::Failure(Detail::ErrnoError())
                     : Result<FileStatus>::Success(ConvertStatus(status));
    });
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
    return Detail::WithPath<FileStatus>(path, [followSymlinks](const auto& native) {
        const DWORD flags =
            FILE_FLAG_BACKUP_SEMANTICS | (followSymlinks ? 0 : FILE_FLAG_OPEN_REPARSE_POINT);
        const auto handle = CreateFileW(
            native.c_str(),
            FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            flags,
            nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return Result<FileStatus>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
        }
        const XOS::Common::ScopeExit release([handle]() noexcept { CloseHandle(handle); });
        return WindowsStatus(handle);
    });
#else
    return Detail::Unsupported<FileStatus>();
#endif
}

/**
 * @brief Query path metadata using an open directory as the lookup base.
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path.
 * @param followSymlinks Whether to resolve the final link.
 * @return File status or an error.
 */
Result<FileStatus> StatAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] bool                   followSymlinks) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_SYMLINK_NOFOLLOW)
    return Detail::WithPath<FileStatus>(path, [&](const auto& native) {
        struct stat status{};
        const int   flags = followSymlinks ? 0 : AT_SYMLINK_NOFOLLOW;
        return ::fstatat(directory, native.c_str(), &status, flags) == 0
                   ? Result<FileStatus>::Success(ConvertStatus(status))
                   : Result<FileStatus>::Failure(Detail::ErrnoError());
    });
#else
    return Detail::Unsupported<FileStatus>();
#endif
}

/**
 * @brief Query status through an open descriptor.
 * @param fd Borrowed descriptor.
 * @return File metadata or an error.
 */
Result<FileStatus> FStat([[maybe_unused]] int fd) {
#ifdef NXR_OS_HAS_POSIX
    struct stat status{};
    return ::fstat(fd, &status) ? Result<FileStatus>::Failure(Detail::ErrnoError())
                                : Result<FileStatus>::Success(ConvertStatus(status));
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
    const auto handle = Detail::GetDescriptorHandle(fd);
    return handle ? WindowsStatus(handle.GetValue())
                  : Result<FileStatus>::Failure(handle.GetError());
#else
    return Detail::Unsupported<FileStatus>();
#endif
}

/**
 * @brief Ask the native runtime to check access to a path.
 * @param path Borrowed path.
 * @param mode Native access mask.
 * @return Access decision or a path or platform error.
 */
Result<bool> Access([[maybe_unused]] XOS::Common::Path::PathView path, [[maybe_unused]] int mode) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    if (mode < 0 || (mode & ~7) != 0) {
        return Result<bool>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Detail::WithPath<bool>(path, [mode](const auto& native) {
#ifdef NXR_OS_HAS_POSIX
        const int status = ::access(native.c_str(), mode);
#else
        // The CRT has read, write and existence flags. Windows ignores X_OK for this query.
        const int status = ::_waccess(native.c_str(), mode & ~1);
#endif
        return Result<bool>::Success(status == 0);
    });
#else
    return Detail::Unsupported<bool>();
#endif
}

/**
 * @brief Change path permissions.
 * @param path Borrowed path.
 * @param mode Native permission bits.
 * @return Success or an error.
 */
Result<void> Chmod([[maybe_unused]] XOS::Common::Path::PathView path, [[maybe_unused]] unsigned mode) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    return Detail::WithPath<void>(path, [mode](const auto& native) {
#ifdef NXR_OS_HAS_POSIX
        return Detail::CheckStatus(::chmod(native.c_str(), static_cast<mode_t>(mode)));
#else
        // Win32 exposes the writable attribute. The access control list is left to the OS.
        return Detail::CheckStatus(::_wchmod(
            native.c_str(), _S_IREAD | static_cast<int>(mode & _S_IWRITE)));
#endif
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Change permissions through an open descriptor.
 * @param fd Borrowed descriptor.
 * @param mode Native permission bits.
 * @return Success or an error.
 */
Result<void> FChmod([[maybe_unused]] int fd, [[maybe_unused]] unsigned mode) {
#ifdef NXR_OS_HAS_POSIX
    return Detail::CheckStatus(::fchmod(fd, static_cast<mode_t>(mode)));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Change file ownership with final-link control.
 * @param path Borrowed path.
 * @param user New user ID or minus one.
 * @param group New group ID or minus one.
 * @param followSymlinks Whether to resolve the final symbolic link.
 * @return Success or an error.
 */
Result<void> Chown(
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] std::int64_t           user,
    [[maybe_unused]] std::int64_t           group,
    [[maybe_unused]] bool                   followSymlinks) {
#ifdef NXR_OS_HAS_POSIX
    if (!IsOwnershipArgument<uid_t>(user) || !IsOwnershipArgument<gid_t>(group)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Detail::WithPath<void>(path, [=](const auto& native) {
        const auto uid = static_cast<uid_t>(user);
        const auto gid = static_cast<gid_t>(group);
        return Detail::CheckStatus(
            followSymlinks ? ::chown(native.c_str(), uid, gid)
                           : ::lchown(native.c_str(), uid, gid));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Change the file creation mask.
 * @param mask New process-wide mask.
 * @return Previous mask or unsupported.
 */
Result<unsigned> Umask([[maybe_unused]] unsigned mask) noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<unsigned>::Success(static_cast<unsigned>(::umask(static_cast<mode_t>(mask))));
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
#if defined(__MINGW32__) && !defined(_UCRT)
    return Result<unsigned>::Success(
        static_cast<unsigned>(::_umask(static_cast<int>(mask & (_S_IREAD | _S_IWRITE)))));
#else
    int       previous = 0;
    const int status   = ::_umask_s(static_cast<int>(mask & (_S_IREAD | _S_IWRITE)), &previous);
    return status == 0
               ? Result<unsigned>::Success(static_cast<unsigned>(previous))
               : Result<unsigned>::Failure(std::error_code(status, std::generic_category()));
#endif
#else
    return Detail::Unsupported<unsigned>();
#endif
}

/**
 * @brief Set a file's logical length.
 * @param path Borrowed path.
 * @param size Desired file size in bytes.
 * @return Success or an error.
 */
Result<void> Truncate(
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] std::uintmax_t         size) {
#ifdef NXR_OS_HAS_NATIVE
    return Detail::WithPath<void>(path, [size](const auto& native) {
        std::error_code error;
        std::filesystem::resize_file(native, size, error);
        return error ? Result<void>::Failure(error) : Result<void>::Success();
    });
#else
    return Detail::Unsupported<void>();
#endif
}

}  // namespace XOS::OS

/**
 * @file native.cc
 * @brief Provides native metadata, identity and path predicates.
 */

#include "../files/large-file-offsets.h"

#include "path.h"
#include "detail.h"
#include "../files/util.h"
#include "../functional/scope-exit.h"
#include "../thread/scoped-blocking-call.h"

#include <cerrno>
#include <cstring>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/vfs.h>
#endif
#endif

#ifdef _WIN32
namespace XOS::Common::Path::Detail {

/**
 * @brief Map common filesystem failures while retaining other Win32 errors.
 * @param error GetLastError() value.
 * @return Portable or native error code.
 */
std::error_code WinError(unsigned long error) noexcept {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return std::make_error_code(std::errc::no_such_file_or_directory);
    case ERROR_ACCESS_DENIED:  return std::make_error_code(std::errc::permission_denied);
    case ERROR_DIRECTORY:      return std::make_error_code(std::errc::not_a_directory);
    case ERROR_INVALID_HANDLE: return std::make_error_code(std::errc::bad_file_descriptor);
    case ERROR_CANT_RESOLVE_FILENAME:
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    default: return {static_cast<int>(error), std::system_category()};
    }
}

}  // namespace XOS::Common::Path::Detail
#endif

namespace XOS::Common::Path {
namespace {

using namespace Detail;
using NativePath = std::filesystem::path;

/**
 * @brief Query whether an entry matches the requested standard file type.
 * @param path Path borrowed from the caller.
 * @param type Expected type, or none to accept any existing entry.
 * @param follow Whether to follow the final link.
 * @return True if the query finds a matching entry.
 */
bool TestType(PathView path, std::filesystem::file_type type, bool follow) {
#ifdef __wasi__
    static_cast<void>(path);
    static_cast<void>(type);
    static_cast<void>(follow);
    return false;
#else
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  scratch;
        const auto& native = BorrowNative(path, scratch);
        if (!IsValidFilePath(native)) {
            return false;
        }
        std::error_code error;
        const auto      status = follow ? std::filesystem::status(native, error)
                                        : std::filesystem::symlink_status(native, error);
        return !error && (type == std::filesystem::file_type::none ? std::filesystem::exists(status)
                                                                   : status.type() == type);
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
#endif
}

#ifdef _WIN32
/**
 * @brief Convert 100-nanosecond Windows file time to Unix seconds.
 * @param time Timestamp from the filesystem.
 * @return Unix seconds including the available fractional part.
 */
double UnixTime(const FILETIME& time) noexcept {
    constexpr std::uint64_t kEpoch = 116444736000000000ULL;
    const auto ticks = (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    return ticks >= kEpoch ? static_cast<double>(ticks - kEpoch) / 10000000.0
                           : -static_cast<double>(kEpoch - ticks) / 10000000.0;
}

/**
 * @brief Take a metadata snapshot from a borrowed Windows handle.
 * @param handle Open file or directory handle.
 * @return Snapshot or Win32 error.
 */
PathResult<FileStat> Snapshot(HANDLE handle) noexcept {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        return PathResult<FileStat>::Failure(WinError(GetLastError()));
    }
    FileStat result;
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        result.type_ = std::filesystem::file_type::directory;
    } else if (GetFileType(handle) == FILE_TYPE_DISK) {
        result.type_ = std::filesystem::file_type::regular;
    }
    result.identity_[0] = info.dwVolumeSerialNumber;
    result.identity_[1] =
        (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
#if _WIN32_WINNT >= 0x0602
    /*
     * Windows 8 and later expose the full ReFS identifier. Older target SDKs expose
     * only the volume and file index already obtained from the same handle above.
     */
    FILE_ID_INFO id{};
    if (GetFileInformationByHandleEx(handle, FileIdInfo, &id, sizeof(id))) {
        result.identity_[0] = id.VolumeSerialNumber;
        std::memcpy(result.identity_.data() + 1, id.FileId.Identifier, 16);
    }
#endif
    result.size_ = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    result.access_time_       = UnixTime(info.ftLastAccessTime);
    result.modification_time_ = UnixTime(info.ftLastWriteTime);
    result.change_time_       = UnixTime(info.ftCreationTime);
    return PathResult<FileStat>::Success(result);
}

/**
 * @brief Check the reparse tag through a handle that does not follow the final entry.
 * @param path Original path.
 * @return Reparse tag, or zero when unavailable.
 */
DWORD ReparseTag(PathView path) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  scratch;
        const auto& native = BorrowNative(path, scratch);
        if (!IsValidFilePath(native)) {
            return 0;
        }
        const auto handle = CreateFileW(
            native.c_str(),
            FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return 0;
        }
        const ScopeExit         close([handle]() noexcept { CloseHandle(handle); });
        FILE_ATTRIBUTE_TAG_INFO entry{};
        return GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &entry, sizeof(entry)) &&
                       (entry.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                   ? entry.ReparseTag
                   : 0;
    } catch (const std::filesystem::filesystem_error&) {
        return 0;
    }
}
#elif defined(__unix__) || defined(__APPLE__)
/**
 * @brief Convert a POSIX timestamp to fractional Unix seconds.
 * @param time Timestamp returned by stat.
 * @return Seconds and nanoseconds represented as a double.
 */
double UnixTime(const timespec& time) noexcept {
    return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_nsec) / 1000000000.0;
}

/**
 * @brief Convert one POSIX stat result to public metadata.
 * @param info Metadata returned by stat or fstat.
 * @return File snapshot.
 */
FileStat Snapshot(const struct stat& info) noexcept {
    FileStat result;
    using Type = std::filesystem::file_type;
    switch (info.st_mode & S_IFMT) {
    case S_IFREG:  result.type_ = Type::regular; break;
    case S_IFDIR:  result.type_ = Type::directory; break;
    case S_IFBLK:  result.type_ = Type::block; break;
    case S_IFCHR:  result.type_ = Type::character; break;
    case S_IFIFO:  result.type_ = Type::fifo; break;
    case S_IFSOCK: result.type_ = Type::socket; break;
    default:       break;
    }
    result.identity_ = {
        static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino), 0};
    result.size_ = static_cast<std::uintmax_t>(info.st_size);
#if defined(__APPLE__) || defined(__NetBSD__)
    result.access_time_       = UnixTime(info.st_atimespec);
    result.modification_time_ = UnixTime(info.st_mtimespec);
    result.change_time_       = UnixTime(info.st_ctimespec);
#else
    result.access_time_       = UnixTime(info.st_atim);
    result.modification_time_ = UnixTime(info.st_mtim);
    result.change_time_       = UnixTime(info.st_ctim);
#endif
    return result;
}
#endif

/**
 * @brief Read metadata from a native handle without consuming it.
 * @param handle Borrowed file handle.
 * @return File snapshot or an error.
 */
PathResult<FileStat> ReadHandle(std::intptr_t handle) {
#ifdef _WIN32
    if (handle == 0 || handle == -1) {
        return PathResult<FileStat>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    return Snapshot(reinterpret_cast<HANDLE>(handle));
#elif defined(__unix__) || defined(__APPLE__)
    struct stat info{};
    if (handle < 0 || handle > std::numeric_limits<int>::max()) {
        return PathResult<FileStat>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (::fstat(static_cast<int>(handle), &info) != 0) {
        return PathResult<FileStat>::Failure(std::error_code(errno, std::generic_category()));
    }
    return PathResult<FileStat>::Success(Snapshot(info));
#else
    static_cast<void>(handle);
    return PathResult<FileStat>::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Extract a field from a filesystem query without changing its error.
 * @tparam T Public field type.
 * @param path Path to query.
 * @param field Member of the file snapshot.
 * @return Field value or filesystem failure.
 */
template <class T>
PathResult<T> ReadField(PathView path, T FileStat::* field) {
    const auto info = Stat(path);
    return info ? PathResult<T>::Success(info.GetValue().*field)
                : PathResult<T>::Failure(info.GetError());
}

}  // namespace

/**
 * @brief Query file metadata and identity by name.
 * @param path Path whose final link is followed.
 * @return Snapshot or an error.
 */
PathResult<FileStat> Stat(PathView path) {
    using Return = PathResult<FileStat>;
#ifdef __wasi__
    static_cast<void>(path);
    return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  scratch;
        const auto& native = BorrowNative(path, scratch);
        if (!IsValidFilePath(native)) {
            return Return::Failure(std::make_error_code(
                native.empty() ? std::errc::no_such_file_or_directory
                               : std::errc::invalid_argument));
        }
#ifdef _WIN32
        const auto handle = CreateFileW(
            native.c_str(),
            FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return Return::Failure(WinError(GetLastError()));
        }
        const ScopeExit close([handle]() noexcept { CloseHandle(handle); });
        return Snapshot(handle);
#elif defined(__unix__) || defined(__APPLE__)
        struct stat info{};
        if (::stat(native.c_str(), &info) != 0) {
            return Return::Failure(std::error_code(errno, std::generic_category()));
        }
        return Return::Success(Snapshot(info));
#else
        return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
    } catch (const std::filesystem::filesystem_error& error) {
        return Return::Failure(error.code());
    }
#endif
}

/**
 * @brief Capture metadata through an existing handle.
 * @param handle Borrowed native handle.
 * @return Filesystem snapshot or a native error.
 */
PathResult<FileStat> Stat(std::intptr_t handle) {
#ifndef __wasi__
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
#endif
    return ReadHandle(handle);
}

/**
 * @brief Read file size from native metadata.
 * @param path Original path.
 * @return Byte size or an error.
 */
PathResult<std::uintmax_t> GetSize(PathView path) {
    return ReadField(path, &FileStat::size_);
}

/**
 * @brief Read the last access time.
 * @param path Original path.
 * @return Unix seconds or an error.
 */
PathResult<double> GetATime(PathView path) {
    return ReadField(path, &FileStat::access_time_);
}

/**
 * @brief Read the last modification time.
 * @param path Original path.
 * @return Unix seconds or an error.
 */
PathResult<double> GetMTime(PathView path) {
    return ReadField(path, &FileStat::modification_time_);
}

/**
 * @brief Read change time on POSIX or creation time on Windows.
 * @param path Original path.
 * @return Unix seconds or an error.
 */
PathResult<double> GetCTime(PathView path) {
    return ReadField(path, &FileStat::change_time_);
}

/**
 * @brief Test existence through symbolic links.
 * @param path Original path.
 * @return True when the target exists.
 */
bool Exists(PathView path) {
    return TestType(path, std::filesystem::file_type::none, true);
}

/**
 * @brief Check a borrowed native handle.
 * @param handle POSIX descriptor or Windows handle.
 * @return True if the handle is open.
 */
bool Exists(std::intptr_t handle) {
#ifdef _WIN32
    DWORD flags = 0;
    return handle != 0 && handle != -1 &&
           GetHandleInformation(reinterpret_cast<HANDLE>(handle), &flags) != 0;
#elif defined(__unix__) || defined(__APPLE__)
    return handle >= 0 && handle <= std::numeric_limits<int>::max() &&
           fcntl(static_cast<int>(handle), F_GETFD) != -1;
#else
    static_cast<void>(handle);
    return false;
#endif
}

/**
 * @brief Test existence without following the final link.
 * @param path Original path.
 * @return True when the entry exists.
 */
bool LExists(PathView path) {
    return TestType(path, std::filesystem::file_type::none, false);
}

/**
 * @brief Test whether a path resolves to a regular file.
 * @param path Original path.
 * @return True for a regular file.
 */
bool IsFile(PathView path) {
    return TestType(path, std::filesystem::file_type::regular, true);
}

/**
 * @brief Test whether a path resolves to a directory.
 * @param path Original path.
 * @return True for a directory.
 */
bool IsDir(PathView path) {
    return TestType(path, std::filesystem::file_type::directory, true);
}

/**
 * @brief Check the type of the final directory entry.
 * @param path Original path.
 * @return True for a symbolic link.
 */
bool IsLink(PathView path) {
#ifdef _WIN32
    return ReparseTag(path) == IO_REPARSE_TAG_SYMLINK;
#else
    return TestType(path, std::filesystem::file_type::symlink, false);
#endif
}

/**
 * @brief Recognize a Windows mount-point reparse tag.
 * @param path Original path.
 * @return True for a junction.
 */
bool IsJunction(PathView path) {
#ifdef _WIN32
    return ReparseTag(path) == IO_REPARSE_TAG_MOUNT_POINT;
#else
    static_cast<void>(path);
    return false;
#endif
}

/**
 * @brief Query the host's mount point relationship.
 * @param path Original path.
 * @return True for a detected filesystem mount point.
 */
bool IsMount(PathView path) {
#ifdef __wasi__
    static_cast<void>(path);
    return false;
#else
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  scratch;
        const auto& native = BorrowNative(path, scratch);
        if (!IsValidFilePath(native)) {
            return false;
        }
#ifdef _WIN32
        const auto absolute = AbsPath(native);
        if (!absolute) {
            return false;
        }
        const auto& spelling           = absolute.GetValue();
        const auto [drive, root, tail] = ParseRoot(spelling);
        if (!drive.empty() && tail.empty() && (!root.empty() || IsSeparator(drive.front()))) {
            return true;
        }
        const auto   full = MakeNative(spelling);
        std::wstring volume(32768, L'\0');
        if (!GetVolumePathNameW(full.c_str(), volume.data(), static_cast<DWORD>(volume.size()))) {
            return false;
        }
        volume.resize(std::char_traits<wchar_t>::length(volume.c_str()));
        const auto normalized = EncodeNative(NativePath(std::move(volume)));
        return NormCase(spelling.substr(0, spelling.find_last_not_of(kSeparators) + 1)) ==
               NormCase(normalized.substr(0, normalized.find_last_not_of(kSeparators) + 1));
#elif defined(__unix__) || defined(__APPLE__)
        auto spelling = native.native();
        // Query the final entry without a trailing slash that could force symlink resolution.
        const auto last = spelling.find_last_not_of('/');
        if (last != spelling.npos) {
            spelling.resize(last + 1);
        }
        struct stat info{};
        if (::lstat(spelling.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) {
            return false;
        }
#ifdef __linux__
        // A btrfs subvolume reports its own root inode even if its device matches the parent.
        constexpr unsigned long kBtrfsMagic = 0x9123683e;
        struct statfs           volume{};
        if (info.st_ino == 256 && ::statfs(spelling.c_str(), &volume) == 0 &&
            static_cast<unsigned long>(volume.f_type) == kBtrfsMagic) {
            return true;
        }
#endif
        spelling.append("/..");
        struct stat parent{};
        return ::stat(spelling.c_str(), &parent) == 0 &&
               (info.st_dev != parent.st_dev || info.st_ino == parent.st_ino);
#else
        return false;
#endif
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
#endif
}

/**
 * @brief Read the persistent Dev Drive state where Windows supports it.
 * @param path Original path.
 * @return True if the underlying local fixed volume has the Dev Drive flag.
 */
bool IsDevDrive(PathView path) {
#ifdef _WIN32
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        const auto absolute = AbsPath(path);
        if (!absolute || HasNul(absolute.GetValue())) {
            return false;
        }
        const auto   full = MakeNative(absolute.GetValue());
        std::wstring volume(32768, L'\0');
        if (!GetVolumePathNameW(full.c_str(), volume.data(), static_cast<DWORD>(volume.size())) ||
            GetDriveTypeW(volume.c_str()) != DRIVE_FIXED) {
            return false;
        }
        const auto handle = CreateFileW(
            volume.c_str(),
            FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return false;
        }
        const ScopeExit                       close([handle]() noexcept { CloseHandle(handle); });
        constexpr ULONG                       kDevVolume = 0x00002000;
        FILE_FS_PERSISTENT_VOLUME_INFORMATION state{};
        state.Version  = 1;
        state.FlagMask = kDevVolume;
        DWORD written  = 0;
        return DeviceIoControl(
                   handle,
                   FSCTL_QUERY_PERSISTENT_VOLUME_STATE,
                   &state,
                   sizeof(state),
                   &state,
                   sizeof(state),
                   &written,
                   nullptr) &&
               (state.VolumeFlags & kDevVolume) != 0;
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
#else
    static_cast<void>(path);
    return false;
#endif
}

/**
 * @brief Compare two independently queried paths.
 * @param first First path.
 * @param second Second path.
 * @return File identity match or the first native error.
 */
PathResult<bool> SameFile(PathView first, PathView second) {
    const auto left = Stat(first);
    if (!left) {
        return PathResult<bool>::Failure(left.GetError());
    }
    const auto right = Stat(second);
    return right ? PathResult<bool>::Success(SameStat(left.GetValue(), right.GetValue()))
                 : PathResult<bool>::Failure(right.GetError());
}

/**
 * @brief Compare the entities referenced by two borrowed handles.
 * @param first First native handle.
 * @param second Second native handle.
 * @return File identity match or the first native error.
 */
PathResult<bool> SameOpenFile(std::intptr_t first, std::intptr_t second) {
#ifndef __wasi__
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
#endif
    const auto left = ReadHandle(first);
    if (!left) {
        return PathResult<bool>::Failure(left.GetError());
    }
    const auto right = ReadHandle(second);
    return right ? PathResult<bool>::Success(SameStat(left.GetValue(), right.GetValue()))
                 : PathResult<bool>::Failure(right.GetError());
}

/**
 * @brief Compare device and identifier rather than timestamps or contents.
 * @param first First file metadata snapshot.
 * @param second Second file metadata snapshot.
 * @return True when both snapshots identify the same file.
 */
bool SameStat(const FileStat& first, const FileStat& second) noexcept {
    return first.identity_ == second.identity_;
}

}  // namespace XOS::Common::Path

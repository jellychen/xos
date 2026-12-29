/**
 * @file file-win.cc
 * @brief Implements regular-file operations on synchronous Windows handles.
 */

#include "file-native.h"

#ifdef _WIN32

#include "../functional/scope-exit.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <windows.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Win32 represents time in 100 ns ticks from 1601-01-01 rather than the Unix epoch.
 */
constexpr std::int64_t kWindowsEpochMicroseconds = 11'644'473'600'000'000;
constexpr std::int64_t kTicksPerMicrosecond      = 10;

/**
 * @brief Decode a Windows filesystem timestamp.
 * @param time Timestamp returned by handle metadata lookup.
 * @return Unix microseconds, or empty for an unavailable timestamp.
 */
std::optional<FileTime> ReadTimestamp(const FILETIME& time) noexcept {
    const auto ticks = (std::uint64_t{time.dwHighDateTime} << 32) | time.dwLowDateTime;
    if (ticks == 0) {
        return std::nullopt;
    }
    const auto micros = static_cast<std::int64_t>(ticks / kTicksPerMicrosecond);
    return FileTime(std::chrono::microseconds(micros - kWindowsEpochMicroseconds));
}

/**
 * @brief Encode a timestamp without overflow or collision with a SetFileTime sentinel.
 * @param time Timestamp to encode.
 * @return Native timestamp or empty when the Win32 representation is unavailable.
 */
std::optional<FILETIME> WriteTimestamp(FileTime time) noexcept {
    const auto     micros = time.time_since_epoch().count();
    constexpr auto kMaxMicros =
        std::numeric_limits<std::int64_t>::max() / kTicksPerMicrosecond - kWindowsEpochMicroseconds;
    // A zero FILETIME asks SetFileTime to leave the attribute untouched.
    if (micros <= -kWindowsEpochMicroseconds || micros > kMaxMicros) {
        return std::nullopt;
    }
    const auto ticks =
        static_cast<std::uint64_t>((micros + kWindowsEpochMicroseconds) * kTicksPerMicrosecond);
    return FILETIME{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
}

/**
 * @brief Normalize common filesystem errors and retain other native statuses.
 * @param code Win32 error returned by the failed operation.
 * @return Typed filesystem error.
 */
std::error_code FileError(DWORD code) noexcept {
    switch (code) {
    case ERROR_ACCESS_DENIED:    return std::make_error_code(std::errc::permission_denied);
    case ERROR_INVALID_HANDLE:   return std::make_error_code(std::errc::bad_file_descriptor);
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:   return std::make_error_code(std::errc::no_such_file_or_directory);
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:   return std::make_error_code(std::errc::file_exists);
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return std::make_error_code(std::errc::no_space_on_device);
    case ERROR_INVALID_FUNCTION:
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED:
        return std::make_error_code(std::errc::operation_not_supported);
    default: return {static_cast<int>(code), std::system_category()};
    }
}

/**
 * @brief Check the exact opened object before doing I/O or truncating it.
 * @param handle Borrowed file handle obtained from CreateFileW.
 * @param noFollow Whether the final path component was opened unresolved.
 * @return Empty status for a regular file, or a native or file type error.
 */
std::error_code CheckRegularFile(HANDLE handle, bool noFollow) noexcept {
    if (GetFileType(handle) != FILE_TYPE_DISK) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        return FileError(GetLastError());
    }
    if (noFollow && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return std::make_error_code(std::errc::too_many_symbolic_link_levels);
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return std::make_error_code(std::errc::is_a_directory);
    }
    return {};
}

/**
 * @brief Encode a native byte offset for a synchronous file operation.
 * @param offset Nonnegative file offset.
 * @return Fresh operation state for one synchronous Win32 call.
 */
OVERLAPPED OperationAt(std::int64_t offset) noexcept {
    const auto bits = static_cast<std::uint64_t>(offset);
    OVERLAPPED operation{};
    operation.Offset     = static_cast<DWORD>(bits);
    operation.OffsetHigh = static_cast<DWORD>(bits >> 32);
    return operation;
}

/**
 * @brief Bound one native transfer by the width of a Win32 byte count.
 * @param count Caller request length.
 * @return Capped request for a single operation.
 */
DWORD NativeCount(std::size_t count) noexcept {
    return static_cast<DWORD>(std::min(count, std::size_t{std::numeric_limits<DWORD>::max()}));
}

}  // namespace

/**
 * @brief Replace a file without closing existing readers or removing the old name first.
 * @param source Absolute name of the regular file to move.
 * @param destination Absolute name to replace on the same volume.
 * @return Empty status or the original Win32 error if neither rename is available.
 * @throws std::bad_alloc If the extended rename request cannot be allocated.
 */
std::error_code ReplaceFileByRename(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
    if (MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return {};
    }
    const std::error_code error(static_cast<int>(GetLastError()), std::system_category());
#if defined(FILE_RENAME_FLAG_POSIX_SEMANTICS) && defined(NTDDI_WIN10_RS1) && \
    NTDDI_VERSION >= NTDDI_WIN10_RS1
    /*
     * An open destination can block a classic rename even with FILE_SHARE_DELETE.
     * On supporting filesystems a single extended rename preserves the old handles.
     */
    if (error.value() != ERROR_ACCESS_DENIED && error.value() != ERROR_SHARING_VIOLATION) {
        return error;
    }
    constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const auto file = CreateFileW(
        source.c_str(), DELETE, kShare, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return error;
    }
    ScopeExit close([file]() noexcept { CloseHandle(file); });

    /*
     * FileNameLength counts UTF-16 bytes without a terminator. The fixed header
     * already reserves one WCHAR, so the zeroed buffer also holds a trailing NUL.
     */
    const auto& name = destination.native();
    if (name.size() > (MAXDWORD - sizeof(FILE_RENAME_INFO)) / sizeof(wchar_t)) {
        return error;
    }
    const auto bytes = name.size() * sizeof(wchar_t);
    const auto size  = static_cast<DWORD>(sizeof(FILE_RENAME_INFO) + bytes);
    auto       data  = std::make_unique<std::byte[]>(size);
    auto*      info  = reinterpret_cast<FILE_RENAME_INFO*>(data.get());
    info->Flags          = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    info->FileNameLength = static_cast<DWORD>(bytes);
    std::memcpy(info->FileName, name.data(), bytes);
    if (SetFileInformationByHandle(file, FileRenameInfoEx, info, size)) {
        return {};
    }
#endif
    return error;
}

/**
 * @brief Open without inheritance and allow other owners to replace the path by rename.
 * @param path Valid native path.
 * @param options Validated access, disposition and link policy.
 * @param shareWrite Whether concurrent writable opens are allowed.
 * @return Owned regular-file handle or an error.
 */
Result<File::Native, std::error_code> OpenRegularFile(
    const std::filesystem::path& path,
    FileOpenOptions              options,
    bool                         shareWrite) noexcept {
    using Opened = Result<File::Native, std::error_code>;
    if (options.access_ == FileAccess::APPEND) {
        // Wine implements append as a length query followed by pwrite, which can lose writes.
        static const bool runsOnWine =
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
        if (runsOnWine) {
            return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
    }
    DWORD access = FILE_READ_ATTRIBUTES;
    switch (options.access_) {
    case FileAccess::READ:       access |= GENERIC_READ; break;
    case FileAccess::WRITE:      access |= GENERIC_WRITE; break;
    case FileAccess::READ_WRITE: access |= GENERIC_READ | GENERIC_WRITE; break;
    case FileAccess::APPEND:     access |= FILE_APPEND_DATA | SYNCHRONIZE; break;
    }
    if (options.write_attributes_) {
        access |= FILE_WRITE_ATTRIBUTES;
    }
    if (options.delete_on_close_) {
        access |= DELETE;
    }
    DWORD disposition = OPEN_EXISTING;
    if (options.disposition_ == FileDisposition::CREATE_EXCLUSIVE) {
        disposition = CREATE_NEW;
    } else if (
        options.disposition_ == FileDisposition::OPEN_OR_CREATE ||
        options.disposition_ == FileDisposition::CREATE_OR_TRUNCATE) {
        disposition = OPEN_ALWAYS;
    }
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
    if (options.no_follow_) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }
    if (options.delete_on_close_) {
        flags |= FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE;
    }
    const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_DELETE | (shareWrite ? FILE_SHARE_WRITE : 0);
    const auto  handle =
        CreateFileW(path.c_str(), access, sharing, nullptr, disposition, flags, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return Opened::Failure(FileError(GetLastError()));
    }
    ScopeExit closeOnFailure([handle]() noexcept { CloseHandle(handle); });
    if (const auto error = CheckRegularFile(handle, options.no_follow_)) {
        return Opened::Failure(error);
    }
    const auto native = reinterpret_cast<File::Native>(handle);
    // Truncate only after validation and keep the original opened object anchored by its handle.
    if (options.disposition_ == FileDisposition::CREATE_OR_TRUNCATE ||
        options.disposition_ == FileDisposition::OPEN_TRUNCATED) {
        if (const auto error = SetNativeFileLength(native, 0)) {
            return Opened::Failure(error);
        }
    }
    closeOnFailure.Release();
    return Opened::Success(native);
}

/**
 * @brief Release one Windows handle.
 * @param handle Owned handle to close.
 * @return Empty status or the native error.
 */
std::error_code CloseNativeFile(File::Native handle) noexcept {
    return CloseHandle(reinterpret_cast<HANDLE>(handle)) ? std::error_code{}
                                                         : FileError(GetLastError());
}

/**
 * @brief Duplicate the handle and disable inheritance on the copy.
 * @param handle Borrowed file handle.
 * @return Owned duplicate or a native error.
 */
Result<File::Native, std::error_code> DuplicateNativeFile(File::Native handle) noexcept {
    using Duplicated   = Result<File::Native, std::error_code>;
    const auto process = GetCurrentProcess();
    HANDLE     copy    = nullptr;
    if (!DuplicateHandle(
            process,
            reinterpret_cast<HANDLE>(handle),
            process,
            &copy,
            0,
            FALSE,
            DUPLICATE_SAME_ACCESS)) {
        return Duplicated::Failure(FileError(GetLastError()));
    }
    return Duplicated::Success(reinterpret_cast<File::Native>(copy));
}

/**
 * @brief Read synchronously using an explicit offset or the native file position.
 * @param handle Borrowed synchronous file handle.
 * @param offset Valid byte offset, or -1 to use the native file position.
 * @param output Nonempty caller-owned destination.
 * @return Count actually read, zero at EOF, or an error.
 */
Result<std::size_t, std::error_code>
ReadNativeFile(File::Native handle, std::int64_t offset, std::span<std::uint8_t> output) noexcept {
    using Transfer  = Result<std::size_t, std::error_code>;
    auto  operation = OperationAt(offset == -1 ? 0 : offset);
    DWORD copied    = 0;
    if (::ReadFile(
            reinterpret_cast<HANDLE>(handle),
            output.data(),
            NativeCount(output.size()),
            &copied,
            offset == -1 ? nullptr : &operation)) {
        return Transfer::Success(copied);
    }
    const auto error = GetLastError();
    return error == ERROR_HANDLE_EOF ? Transfer::Success(0) : Transfer::Failure(FileError(error));
}

/**
 * @brief Write synchronously at an explicit offset, or use the OS append operation.
 * @param handle Borrowed synchronous file handle.
 * @param offset Valid byte offset, or -1 for a native append operation.
 * @param input Nonempty bytes in caller storage.
 * @return Count actually written or an error.
 */
Result<std::size_t, std::error_code> WriteNativeFileAt(
    File::Native                  handle,
    std::int64_t                  offset,
    std::span<const std::uint8_t> input) noexcept {
    using Transfer = Result<std::size_t, std::error_code>;
    // An append-only handle places each synchronous write at EOF.
    auto  operation = OperationAt(offset == -1 ? 0 : offset);
    DWORD copied    = 0;
    return ::WriteFile(
               reinterpret_cast<HANDLE>(handle),
               input.data(),
               NativeCount(input.size()),
               &copied,
               offset == -1 ? nullptr : &operation)
               ? Transfer::Success(copied)
               : Transfer::Failure(FileError(GetLastError()));
}

/**
 * @brief Read the logical length via the opened handle.
 * @param handle Borrowed regular file handle.
 * @return Current byte length or an error.
 */
Result<std::int64_t, std::error_code> GetNativeFileLength(File::Native handle) noexcept {
    using Length = Result<std::int64_t, std::error_code>;
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(reinterpret_cast<HANDLE>(handle), &length)) {
        return Length::Failure(FileError(GetLastError()));
    }
    return length.QuadPart >= 0 ? Length::Success(length.QuadPart)
                                : Length::Failure(std::make_error_code(std::errc::value_too_large));
}

/**
 * @brief Read length and timestamps together through a native open handle.
 * @param handle Borrowed regular file handle.
 * @return Metadata including filesystem-supported timestamps, or an error.
 */
Result<FileInfo, std::error_code> GetNativeFileInfo(File::Native handle) noexcept {
    using Metadata = Result<FileInfo, std::error_code>;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(reinterpret_cast<HANDLE>(handle), &info)) {
        return Metadata::Failure(FileError(GetLastError()));
    }
    const auto size = (std::uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
    if (size > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        return Metadata::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Metadata::Success(
        {static_cast<std::int64_t>(size),
         ReadTimestamp(info.ftLastAccessTime),
         ReadTimestamp(info.ftLastWriteTime),
         ReadTimestamp(info.ftCreationTime)});
}

/**
 * @brief Update access and modification times using the original handle.
 * @param handle Borrowed handle with FILE_WRITE_ATTRIBUTES access.
 * @param lastAccessed Wall-clock access time.
 * @param lastModified Wall-clock content modification time.
 * @return Empty status, a range error, or the native file API error.
 */
std::error_code
SetNativeFileTimes(File::Native handle, FileTime lastAccessed, FileTime lastModified) noexcept {
    const auto access       = WriteTimestamp(lastAccessed);
    const auto modification = WriteTimestamp(lastModified);
    if (!access || !modification) {
        return std::make_error_code(std::errc::value_too_large);
    }
    return SetFileTime(reinterpret_cast<HANDLE>(handle), nullptr, &*access, &*modification)
               ? std::error_code{}
               : FileError(GetLastError());
}

/**
 * @brief Resize a regular file through the handle without seeking before truncating.
 * @param handle Borrowed handle supporting file writes.
 * @param length Nonnegative byte length.
 * @return Empty status or an error.
 */
std::error_code SetNativeFileLength(File::Native handle, std::int64_t length) noexcept {
    FILE_END_OF_FILE_INFO info{};
    info.EndOfFile.QuadPart = length;
    return SetFileInformationByHandle(
               reinterpret_cast<HANDLE>(handle), FileEndOfFileInfo, &info, sizeof(info))
               ? std::error_code{}
               : FileError(GetLastError());
}

/**
 * @brief Flush already submitted writes to the open file.
 * @param handle Borrowed writable handle.
 * @return Empty status or the native error.
 */
std::error_code FlushNativeFile(File::Native handle) noexcept {
    return FlushFileBuffers(reinterpret_cast<HANDLE>(handle)) ? std::error_code{}
                                                              : FileError(GetLastError());
}

/**
 * @brief Take or release a byte-range lock that covers all supported file offsets.
 * @param handle Borrowed synchronous file handle.
 * @param mode Lock to acquire, or empty to release.
 * @return Empty status, contention, or a native error.
 */
std::error_code SetNativeFileLock(
    File::Native                  handle,
    std::optional<File::LockMode> mode) noexcept {
    const auto     native = reinterpret_cast<HANDLE>(handle);
    OVERLAPPED     range{};
    constexpr auto kRangePart = std::numeric_limits<DWORD>::max();
    if (!mode) {
        return UnlockFileEx(native, 0, kRangePart, kRangePart, &range) ? std::error_code{}
                                                                       : FileError(GetLastError());
    }
    const DWORD flags = LOCKFILE_FAIL_IMMEDIATELY |
                        (*mode == File::LockMode::EXCLUSIVE ? LOCKFILE_EXCLUSIVE_LOCK : 0);
    if (LockFileEx(native, flags, 0, kRangePart, kRangePart, &range)) {
        return {};
    }
    const auto error = GetLastError();
    return error == ERROR_LOCK_VIOLATION
               ? std::make_error_code(std::errc::resource_unavailable_try_again)
               : FileError(error);
}

}  // namespace XOS::Common::Detail

#endif

/**
 * @file volume-file.cc
 * @brief Native Windows file I/O and exclusive write access for LOG-only builds.
 */

#include "../volume-file.h"

#include <cerrno>
#include <new>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Translate a failed Win32 file operation before another call changes the error.
 * @return Corresponding positive errno.
 */
int Failure() noexcept {
    switch (GetLastError()) {
    case ERROR_LOCK_VIOLATION:
    case ERROR_SHARING_VIOLATION:   return EBUSY;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
    case ERROR_DISK_QUOTA_EXCEEDED: return ENOSPC;
    case ERROR_ACCESS_DENIED:       return EACCES;
    case ERROR_WRITE_PROTECT:       return EROFS;
    case ERROR_FILE_TOO_LARGE:      return EFBIG;
    case ERROR_OUTOFMEMORY:
    case ERROR_NOT_ENOUGH_MEMORY:   return ENOMEM;
    default:                        return EIO;
    }
}

/**
 * @brief Build the absolute byte position for a synchronous Win32 transfer.
 * @param offset Nonnegative physical position.
 * @return Zero-initialized request with both offset fields set.
 */
OVERLAPPED Position(std::int64_t offset) noexcept {
    OVERLAPPED position{};
    position.Offset     = static_cast<DWORD>(offset);
    position.OffsetHigh = static_cast<DWORD>(offset >> 32);
    return position;
}

}

/**
 * @brief Open a UTF-8 volume path with write and delete sharing denied until Close.
 * @param path Absolute UTF-8 host path.
 * @param create Allow a missing file to be created only for ordinary engine opens.
 * @return Zero on success or a positive errno.
 */
int VolumeFile::Open(const char* path, bool create) noexcept {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    if (count <= 0) {
        return EINVAL;
    }
    auto* wide = new (std::nothrow) wchar_t[count];
    if (!wide) {
        return ENOMEM;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, count) != count) {
        delete[] wide;
        return EINVAL;
    }
    const auto file = CreateFileW(
        wide,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        create ? OPEN_ALWAYS : OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    const int error = file == INVALID_HANDLE_VALUE ? Failure() : 0;
    delete[] wide;
    if (error) {
        return error;
    }
    handle_ = reinterpret_cast<std::intptr_t>(file);
    return 0;
}

/**
 * @brief Close the handle and release its sharing restrictions.
 * @return Zero or a positive errno.
 */
int VolumeFile::Close() noexcept {
    const auto file = reinterpret_cast<HANDLE>(handle_);
    handle_         = -1;
    return CloseHandle(file) ? 0 : Failure();
}

/**
 * @brief Read a complete range with explicit 64-bit offsets.
 * @param output Destination bytes.
 * @param count Required byte count.
 * @param offset Physical byte position.
 * @return Bytes read, fewer than requested only at EOF, or a negative errno.
 */
int VolumeFile::Read(void* output, int count, std::int64_t offset) const noexcept {
    int done = 0;
    while (done < count) {
        auto  position = Position(offset + done);
        DWORD bytes    = 0;
        if (!ReadFile(
                reinterpret_cast<HANDLE>(handle_),
                static_cast<char*>(output) + done,
                static_cast<DWORD>(count - done),
                &bytes,
                &position)) {
            return GetLastError() == ERROR_HANDLE_EOF ? done : -Failure();
        }
        if (!bytes) {
            break;
        }
        done += static_cast<int>(bytes);
    }
    return done;
}

/**
 * @brief Complete all short transfers before reporting a successful write.
 * @param input Source bytes.
 * @param count Required byte count.
 * @param offset Physical byte position.
 * @return Zero or a positive errno.
 */
int VolumeFile::Write(const void* input, int count, std::int64_t offset) const noexcept {
    int done = 0;
    while (done < count) {
        auto  position = Position(offset + done);
        DWORD bytes    = 0;
        if (!WriteFile(
                reinterpret_cast<HANDLE>(handle_),
                static_cast<const char*>(input) + done,
                static_cast<DWORD>(count - done),
                &bytes,
                &position)) {
            return Failure();
        }
        if (!bytes) {
            return EIO;
        }
        done += static_cast<int>(bytes);
    }
    return 0;
}

/**
 * @brief Wait for file data and length to pass the host barrier.
 * @return Zero or a positive errno.
 */
int VolumeFile::Sync() const noexcept {
    return FlushFileBuffers(reinterpret_cast<HANDLE>(handle_)) ? 0 : Failure();
}

/**
 * @brief Update the host length after releasing all active mappings.
 * @param length Physical end in bytes.
 * @return Zero or a positive errno.
 */
int VolumeFile::Truncate(std::int64_t length) const noexcept {
    const auto    file = reinterpret_cast<HANDLE>(handle_);
    LARGE_INTEGER end{};
    end.QuadPart = length;
    return SetFilePointerEx(file, end, nullptr, FILE_BEGIN) && SetEndOfFile(file) ? 0 : Failure();
}

/**
 * @brief Determine the length of the open host file.
 * @return Physical length in bytes or minus one on failure.
 */
std::int64_t VolumeFile::Size() const noexcept {
    LARGE_INTEGER length{};
    return GetFileSizeEx(reinterpret_cast<HANDLE>(handle_), &length) ? length.QuadPart : -1;
}

}

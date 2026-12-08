/**
 * @file mapped-file-native.cc
 * @brief Implements aligned native mappings, storage reservation and flushing.
 */

#include "large-file-offsets.h"

#include "mapped-file-native.h"
#include "../functional/scope-exit.h"

#include <algorithm>
#include <array>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__) || defined(__unix__)
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Result holding an allocated native view or a concrete system failure.
 */
using View = Result<void*, std::error_code>;

#if defined(_WIN32)
/**
 * @brief Convert a native view error, keeping unsupported operations portable.
 * @param code Win32 error code.
 * @return Typed system status.
 */
std::error_code ViewError(DWORD code) noexcept {
    switch (code) {
    case ERROR_INVALID_FUNCTION:
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED:
        return std::make_error_code(std::errc::operation_not_supported);
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return std::make_error_code(std::errc::no_space_on_device);
    default:                     return {static_cast<int>(code), std::system_category()};
    }
}
#elif defined(__APPLE__) || defined(__unix__)
/**
 * @brief Retry an interruptible native operation and preserve its failure status.
 * @param operation Syscall wrapper using the C negative-result convention.
 * @return Final syscall result.
 */
template <class Operation>
int RetryInterrupted(Operation operation) noexcept {
    int result;
    do {
        result = operation();
    } while (result < 0 && errno == EINTR);
    return result;
}

/**
 * @brief Normalize native unsupported-operation codes that differ on some POSIX systems.
 * @param error Native filesystem status.
 * @return Portable unsupported status or the original error.
 */
std::error_code NormalizeUnsupported(std::error_code error) noexcept {
    return error == std::errc::function_not_supported || error == std::errc::not_supported
               ? std::make_error_code(std::errc::operation_not_supported)
               : error;
}

#if defined(__linux__) || defined(__FreeBSD__) || defined(__APPLE__)
/**
 * @brief Check whether positioned writes can replace an unavailable reservation operation.
 * @param error Native preallocation status.
 * @return True if the allocation mechanism may be unavailable.
 */
bool CanWriteInstead(std::error_code error) noexcept {
    return NormalizeUnsupported(error) == std::errc::operation_not_supported ||
           error == std::errc::operation_not_permitted || error == std::errc::permission_denied ||
           error == std::errc::invalid_argument;
}
#endif
#endif

/**
 * @brief Allocate new bytes in chunks when native range reservation is unavailable.
 * @param file Open writable file.
 * @param offset Start to write, at or beyond the old end.
 * @param end Exclusive end to write.
 * @return Empty status or the first write error.
 */
std::error_code WriteNewExtent(File& file, std::int64_t offset, std::int64_t end) noexcept {
    static constexpr std::array<std::uint8_t, 64 * 1024> kZeros{};
    while (offset < end) {
        const auto count   = std::min(end - offset, static_cast<std::int64_t>(kZeros.size()));
        const auto written = file.WriteAtBestEffort(
            offset, std::span(kZeros).first(static_cast<std::size_t>(count)));
        if (written.error_) {
            return written.error_;
        }
        offset += count;
    }
    return {};
}

}  // namespace

/**
 * @brief Retrieve the native offset granularity for a view.
 * @return Byte alignment, or zero if the operating system has no mapping backend.
 */
std::size_t FileMappingAlignment() noexcept {
#if defined(_WIN32)
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwAllocationGranularity;
#elif defined(__APPLE__) || defined(__unix__)
    const auto page = sysconf(_SC_PAGESIZE);
    return page > 0 ? static_cast<std::size_t>(page) : 0;
#else
    return 0;
#endif
}

/**
 * @brief Allocate an extending view, preserving existing content.
 * @param file Open writable file.
 * @param offset First requested byte.
 * @param end Exclusive end of the view.
 * @param currentLength Existing file length.
 * @return Empty status or a native error.
 */
std::error_code AllocateFileView(
    File&        file,
    std::int64_t offset,
    std::int64_t end,
    std::int64_t currentLength) noexcept {
#if defined(__linux__)
    const auto fd = static_cast<int>(file.GetNativeHandle());
    if (RetryInterrupted([&] { return fallocate(fd, 0, offset, end - offset); }) == 0) {
        return {};
    }
    const std::error_code error(errno, std::generic_category());
    if (!CanWriteInstead(error)) {
        return error;
    }
#elif defined(__FreeBSD__)
    const auto fd = static_cast<int>(file.GetNativeHandle());
    int        status;
    do {
        status = posix_fallocate(fd, offset, end - offset);
    } while (status == EINTR);
    if (status == 0) {
        return {};
    }
    const std::error_code error(status, std::generic_category());
    if (!CanWriteInstead(error)) {
        return error;
    }
#elif defined(__APPLE__)
    // Preallocate contiguous logical growth from EOF. A disjoint range can keep the gap sparse.
    if (offset <= currentLength && end > currentLength) {
        const auto fd = static_cast<int>(file.GetNativeHandle());
        fstore_t   allocation{F_ALLOCATEALL, F_PEOFPOSMODE, 0, end - currentLength, 0};
        if (RetryInterrupted([&] { return fcntl(fd, F_PREALLOCATE, &allocation); }) == 0) {
            return file.SetLength(end);
        }
        const std::error_code error(errno, std::generic_category());
        if (!CanWriteInstead(error)) {
            return error;
        }
    }
#endif
    return WriteNewExtent(file, std::max(offset, currentLength), end);
}

/**
 * @brief Create the aligned view through the native mapping API.
 * @param handle Borrowed file handle.
 * @param offset Aligned file offset.
 * @param size Nonempty view length in bytes.
 * @param access Protection and persistence policy.
 * @return Native base address or a filesystem error.
 */
View MapNativeFile(
    File::Native       handle,
    std::int64_t       offset,
    std::size_t        size,
    MappedFile::Access access) noexcept {
#if defined(_WIN32) || defined(__APPLE__) || defined(__unix__)
    using Access = MappedFile::Access;
#endif
#if defined(_WIN32)
    DWORD protection = PAGE_READWRITE;
    DWORD viewAccess = FILE_MAP_WRITE;
    if (access == Access::READ_ONLY) {
        protection = PAGE_READONLY;
        viewAccess = FILE_MAP_READ;
    } else if (access == Access::READ_WRITE_COPY) {
        protection = PAGE_WRITECOPY;
        viewAccess = FILE_MAP_COPY;
    }
    const auto mapping =
        CreateFileMappingW(reinterpret_cast<HANDLE>(handle), nullptr, protection, 0, 0, nullptr);
    if (!mapping) {
        return View::Failure(ViewError(GetLastError()));
    }
    const ScopeExit close([mapping]() noexcept { CloseHandle(mapping); });
    const auto      position = static_cast<std::uint64_t>(offset);
    auto*           address  = MapViewOfFile(
        mapping,
        viewAccess,
        static_cast<DWORD>(position >> 32),
        static_cast<DWORD>(position),
        size);
    return address ? View::Success(address) : View::Failure(ViewError(GetLastError()));
#elif defined(__APPLE__) || defined(__unix__)
    static_assert(sizeof(off_t) >= sizeof(std::int64_t));
    const bool writable = access != Access::READ_ONLY;
    const bool shared   = writable && access != Access::READ_WRITE_COPY;
    auto*      address  = mmap(
        nullptr,
        size,
        PROT_READ | (writable ? PROT_WRITE : 0),
        shared ? MAP_SHARED : MAP_PRIVATE,
        static_cast<int>(handle),
        offset);
    if (address == MAP_FAILED) {
        const std::error_code error(errno, std::generic_category());
        return View::Failure(
            error == std::errc::no_such_device
                ? std::make_error_code(std::errc::operation_not_supported)
                : NormalizeUnsupported(error));
    }
    if (!address) {
        munmap(address, size);
        return View::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    return View::Success(address);
#else
    static_cast<void>(handle);
    static_cast<void>(offset);
    static_cast<void>(size);
    static_cast<void>(access);
    return View::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Release both the prefix and the exposed portion of a native view.
 * @param address Aligned native base address.
 * @param size Nonempty view length in bytes.
 */
void UnmapNativeFile(void* address, std::size_t size) noexcept {
#if defined(_WIN32)
    static_cast<void>(size);
    UnmapViewOfFile(address);
#elif defined(__APPLE__) || defined(__unix__)
    munmap(address, size);
#else
    static_cast<void>(address);
    static_cast<void>(size);
#endif
}

/**
 * @brief Synchronize dirty shared pages through the native view.
 * @param address Aligned native base address.
 * @param size Native view length in bytes.
 * @return Empty status or a native error.
 */
std::error_code FlushNativeFileView(void* address, std::size_t size) noexcept {
#if defined(_WIN32)
    return FlushViewOfFile(address, size) ? std::error_code{} : ViewError(GetLastError());
#elif defined(__APPLE__) || defined(__unix__)
    if (RetryInterrupted([&] { return msync(address, size, MS_SYNC); }) == 0) {
        return {};
    }
    return NormalizeUnsupported({errno, std::generic_category()});
#else
    static_cast<void>(address);
    static_cast<void>(size);
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Detail

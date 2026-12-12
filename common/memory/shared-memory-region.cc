/**
 * @file shared-memory-region.cc
 * @brief Allocates native shared backing and manages separate read and write capabilities.
 */

#include "../files/large-file-offsets.h"

#include "shared-memory-region.h"
#include "../numerics/checked-math.h"

#include <limits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include "../files/posix-descriptor.h"
#include "../files/temporary-directory.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Result of acquiring an owned native capability.
 */
using HandleResult = Result<SharedMemoryHandle, std::error_code>;

/**
 * @brief Result of acquiring an owned region.
 */
using RegionResult = Result<SharedMemoryRegion, std::error_code>;

/**
 * @brief Result of mapping an existing region.
 */
using MappingResult = Result<SharedMemoryMapping, std::error_code>;

/**
 * @brief Retrieve the error of the last failed native operation.
 * @return Native error in the appropriate system category.
 */
std::error_code LastError() noexcept {
#ifdef _WIN32
    return {static_cast<int>(GetLastError()), std::system_category()};
#else
    return {errno, std::generic_category()};
#endif
}

/**
 * @brief Check whether a requested region length can be mapped as a span.
 * @param size Logical extent.
 * @return True for a positive, representable span length.
 */
bool CanMapSize(std::size_t size) noexcept {
    return size != 0 &&
           size <= static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
}

/**
 * @brief Duplicate a known native read capability in the current process.
 * @param existing Handle owned by the region.
 * @return Independent read-only handle with inheritance disabled.
 */
HandleResult DuplicateReader(const SharedMemoryHandle& existing) noexcept {
    if (!existing) {
        return HandleResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
#ifdef _WIN32
    HANDLE     copy    = nullptr;
    const auto process = GetCurrentProcess();
    if (!DuplicateHandle(
            process,
            reinterpret_cast<HANDLE>(existing.Get()),
            process,
            &copy,
            FILE_MAP_READ,
            FALSE,
            0)) {
        return HandleResult::Failure(LastError());
    }
    return HandleResult::Success(
        SharedMemoryHandle::Adopt(reinterpret_cast<SharedMemoryHandle::Native>(copy)));
#else
    const auto copy = Detail::DuplicateCloseOnExec(static_cast<int>(existing.Get()), 0);
    return copy < 0 ? HandleResult::Failure(LastError())
                    : HandleResult::Success(SharedMemoryHandle::Adopt(copy));
#endif
}

#ifndef _WIN32

/**
 * @brief Allocate and initialize bytes on filesystems that cannot reserve the extent directly.
 * @param file Owned descriptor of the new empty backing object.
 * @param length Logical byte length to initialize.
 * @return Empty status or the first write failure.
 */
std::error_code Materialize(int file, off_t length) noexcept {
    // Avoid sparse backing so storage exhaustion is reported during creation, before mapping.
    static constexpr std::array<std::uint8_t, 64 * 1024> kZeroes{};
    off_t                                                offset = 0;
    while (offset < length) {
        const auto count   = std::min(length - offset, static_cast<off_t>(kZeroes.size()));
        const auto written = pwrite(file, kZeroes.data(), static_cast<std::size_t>(count), offset);
        if (written < 0 && errno == EINTR) {
            continue;
        }
        if (written <= 0) {
            return written < 0 ? LastError() : std::make_error_code(std::errc::io_error);
        }
        offset += written;
    }
    return {};
}

/**
 * @brief Reserve zero-initialized backing storage before publishing the region.
 * @param file Writable descriptor of a newly created file.
 * @param length Positive region length.
 * @return Empty status or a native allocation error.
 */
std::error_code PrepareBacking(int file, off_t length) noexcept {
#if defined(__APPLE__)
    // Reserve from the empty file's physical end and then set its advertised logical length.
    fstore_t allocation{};
    allocation.fst_flags   = F_ALLOCATEALL;
    allocation.fst_posmode = F_PEOFPOSMODE;
    allocation.fst_length  = length;
    int allocated;
    do {
        allocated = fcntl(file, F_PREALLOCATE, &allocation);
    } while (allocated < 0 && errno == EINTR);
    if (allocated == 0) {
        int resized;
        do {
            resized = ftruncate(file, length);
        } while (resized < 0 && errno == EINTR);
        return resized < 0 ? LastError() : std::error_code{};
    }
    if (errno != ENOTSUP && errno != EINVAL && errno != ENOSYS) {
        return LastError();
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    // posix_fallocate reserves the extent and extends the file on success.
    int result;
    do {
        result = posix_fallocate(file, 0, length);
    } while (result == EINTR);
    if (result != EOPNOTSUPP && result != ENOSYS && result != EINVAL) {
        return {result, std::generic_category()};
    }
#endif
    return Materialize(file, length);
}

/**
 * @brief Check descriptor authority and verify the publisher's size metadata.
 * @param reader Borrowed local descriptor to inspect.
 * @param size Declared logical extent.
 * @return Empty status or a descriptor, protection or size error.
 */
std::error_code ValidateReader(const SharedMemoryHandle& reader, std::size_t size) noexcept {
    const auto descriptor = static_cast<int>(reader.Get());
    const auto mode       = fcntl(descriptor, F_GETFL);
    if (mode < 0) {
        return LastError();
    }
#ifdef O_PATH
    // F_GETFL reports access bits equal to O_RDONLY for metadata-only descriptors.
    if ((mode & O_PATH) != 0) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
#endif
    if ((mode & O_ACCMODE) != O_RDONLY) {
        return std::make_error_code(std::errc::permission_denied);
    }

    // Confirm the entire advertised mapping is present in the actual backing object.
    struct stat statInfo{};
    if (fstat(descriptor, &statInfo) != 0) {
        return LastError();
    }
    if (!S_ISREG(statInfo.st_mode) || !std::cmp_equal(statInfo.st_size, size)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    return {};
}
#endif

}  // namespace

/**
 * @brief Take the independent read and write authorities.
 * @param readOnly Capability for read mappings and transport.
 * @param writable Optional producer write capability.
 * @param size Logical byte extent.
 */
SharedMemoryRegion::SharedMemoryRegion(
    SharedMemoryHandle readOnly,
    SharedMemoryHandle writable,
    std::size_t        size) noexcept
    : read_only_(std::move(readOnly)), writable_(std::move(writable)), size_(size) {
}

/**
 * @brief Move both native authorities and clear the source size.
 * @param other Region to move from.
 */
SharedMemoryRegion::SharedMemoryRegion(SharedMemoryRegion&& other) noexcept
    : read_only_(std::move(other.read_only_)),
      writable_(std::move(other.writable_)),
      size_(std::exchange(other.size_, 0)) {
}

/**
 * @brief Replace the current capabilities with another region's capabilities.
 * @param other Region to move from.
 * @return This instance.
 */
SharedMemoryRegion& SharedMemoryRegion::operator=(SharedMemoryRegion&& other) noexcept {
    if (this != &other) {
        read_only_ = std::move(other.read_only_);
        writable_  = std::move(other.writable_);
        size_      = std::exchange(other.size_, 0);
    }
    return *this;
}

/**
 * @brief Allocate backing and obtain an independent read-only capability before returning.
 * @param size Positive logical byte length.
 * @return Owned read/write producer region or an operating-system or range error.
 * @throws std::bad_alloc If temporary paths cannot be allocated.
 */
Result<SharedMemoryRegion, std::error_code> SharedMemoryRegion::Create(std::size_t size) {
    return CreateImpl(size, nullptr);
}

/**
 * @brief Allocate a region using an explicitly selected staging directory.
 * @param size Positive logical byte length.
 * @param stagingDirectory Existing private directory.
 * @return Owner or the reason the staging policy could not be used.
 * @throws std::bad_alloc If temporary paths cannot be allocated.
 */
Result<SharedMemoryRegion, std::error_code> SharedMemoryRegion::Create(
    std::size_t                  size,
    const std::filesystem::path& stagingDirectory) {
    return CreateImpl(size, &stagingDirectory);
}

/**
 * @brief Allocate backing and obtain distinct read and write capabilities.
 * @param size Positive logical byte length.
 * @param stagingDirectory Private app directory, or null for native defaults.
 * @return Owned region or a typed failure.
 * @throws std::bad_alloc If temporary paths cannot be allocated.
 */
Result<SharedMemoryRegion, std::error_code> SharedMemoryRegion::CreateImpl(
    std::size_t                  size,
    const std::filesystem::path* stagingDirectory) {
    if (!CanMapSize(size)) {
        return RegionResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef _WIN32
    if (stagingDirectory) {
        return RegionResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    // Pagefile-backed sections have no name and are not inheritable by default.
    const auto length = static_cast<std::uint64_t>(size);
    const auto handle = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        static_cast<DWORD>(length >> 32),
        static_cast<DWORD>(length),
        nullptr);
    if (!handle) {
        return RegionResult::Failure(LastError());
    }
    auto writer = SharedMemoryHandle::Adopt(reinterpret_cast<SharedMemoryHandle::Native>(handle));
    auto reader = DuplicateReader(writer);
    if (!reader) {
        return RegionResult::Failure(reader.GetError());
    }
    return RegionResult::Success(
        SharedMemoryRegion(std::move(reader).GetValue(), std::move(writer), size));
#elif !defined(O_CLOEXEC)
    return RegionResult::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
    const auto length = CheckedCast<off_t>(size);
    if (!length) {
        return RegionResult::Failure(std::make_error_code(std::errc::value_too_large));
    }

    // Mobile hosts can supply their app-private cache directory even without a usable TMPDIR.
    auto directory = stagingDirectory ? TemporaryDirectory::Create(*stagingDirectory)
                                      : TemporaryDirectory::Create();
    if (!directory) {
        return RegionResult::Failure(directory.GetError());
    }
    const auto path = directory.GetValue().Path() / "region";
    const auto file = open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) {
        return RegionResult::Failure(LastError());
    }
    auto writer = SharedMemoryHandle::Adopt(file);
    if (const auto error = PrepareBacking(file, *length)) {
        return RegionResult::Failure(error);
    }
    if (fchmod(file, 0400) != 0) {
        return RegionResult::Failure(LastError());
    }
    const auto readerFile = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (readerFile < 0) {
        return RegionResult::Failure(LastError());
    }
    auto reader = SharedMemoryHandle::Adopt(readerFile);
    if (unlink(path.c_str()) != 0) {
        return RegionResult::Failure(LastError());
    }
    return RegionResult::Success(SharedMemoryRegion(std::move(reader), std::move(writer), size));
#endif
}

/**
 * @brief Narrow or verify the imported native authority, then test that its extent can be mapped.
 * @param handle Owned capability from a trusted publisher.
 * @param size Declared logical extent.
 * @return Read-only region or a size, handle or mapping error.
 */
Result<SharedMemoryRegion, std::error_code> SharedMemoryRegion::ImportReadOnly(
    SharedMemoryHandle handle,
    std::size_t        size) noexcept {
    if (!CanMapSize(size) || !handle) {
        return RegionResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifndef _WIN32
    if (const auto error = ValidateReader(handle, size)) {
        return RegionResult::Failure(error);
    }
#endif

    // Keep a non-inheritable read-only duplicate even if the transport delivered an inheritable
    // handle.
    auto reader = DuplicateReader(handle);
    if (!reader) {
        return RegionResult::Failure(reader.GetError());
    }
    SharedMemoryRegion region(std::move(reader).GetValue(), {}, size);
#ifdef _WIN32
    // A mapping probe verifies the declared extent and that the incoming handle identifies a
    // section.
    const auto mapping = region.MapReadOnly();
    if (!mapping) {
        return RegionResult::Failure(mapping.GetError());
    }
#endif
    return RegionResult::Success(std::move(region));
}

/**
 * @brief Return the stored logical length.
 * @return Bytes in a view, or zero for a moved-from region.
 */
std::size_t SharedMemoryRegion::Size() const noexcept {
    return size_;
}

/**
 * @brief Copy only the read capability for transport.
 * @return Independent transfer handle or a native error.
 */
Result<SharedMemoryHandle, std::error_code> SharedMemoryRegion::DuplicateReadOnlyHandle()
    const noexcept {
    return DuplicateReader(read_only_);
}

/**
 * @brief Open a shared view restricted to reads by the OS.
 * @return Borrowable readable mapping or a native error.
 */
Result<SharedMemoryMapping, std::error_code> SharedMemoryRegion::MapReadOnly() const noexcept {
    return Map(read_only_, false);
}

/**
 * @brief Open a shared writable view using the producer's native capability.
 * @return Writable mapping or an error when write access is unavailable.
 */
Result<SharedMemoryMapping, std::error_code> SharedMemoryRegion::MapWritable() const noexcept {
    if (read_only_ && !writable_) {
        return MappingResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return Map(writable_, true);
}

/**
 * @brief Establish the requested native view over the region.
 * @param handle Owned capability for the requested view.
 * @param writable Whether to request write access.
 * @return Independently owned mapping or a native error.
 */
Result<SharedMemoryMapping, std::error_code> SharedMemoryRegion::Map(
    const SharedMemoryHandle& handle,
    bool                      writable) const noexcept {
    if (!handle) {
        return MappingResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
#ifdef _WIN32
    auto* address = MapViewOfFile(
        reinterpret_cast<HANDLE>(handle.Get()),
        writable ? FILE_MAP_WRITE : FILE_MAP_READ,
        0,
        0,
        size_);
    if (!address) {
        return MappingResult::Failure(LastError());
    }
#else
    auto* address = mmap(
        nullptr,
        size_,
        writable ? PROT_READ | PROT_WRITE : PROT_READ,
        MAP_SHARED,
        static_cast<int>(handle.Get()),
        0);
    if (address == MAP_FAILED) {
        return MappingResult::Failure(LastError());
    }
    if (!address) {
        munmap(address, size_);
        return MappingResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
#endif
    return MappingResult::Success(SharedMemoryMapping(address, size_, writable));
}

}  // namespace XOS::Common

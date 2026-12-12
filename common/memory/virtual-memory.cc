/**
 * @file virtual-memory.cc
 * @brief Manages anonymous pages through Windows and POSIX virtual memory APIs.
 */

#include "virtual-memory.h"
#include "../numerics/checked-math.h"

#include <limits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Error from the previous native virtual-memory operation.
 * @return Native system error.
 */
std::error_code MemoryError() noexcept {
#ifdef _WIN32
    return {static_cast<int>(GetLastError()), std::system_category()};
#else
    return {errno, std::generic_category()};
#endif
}

}  // namespace

/**
 * @brief Adopt allocated writable pages.
 * @param address Native address of the allocation.
 * @param bytes Logical byte count.
 * @param allocated Page-rounded allocation length.
 */
VirtualMemory::VirtualMemory(void* address, std::size_t bytes, std::size_t allocated) noexcept
    : address_(address), size_(bytes), allocated_(allocated), writable_(true) {
}

/**
 * @brief Move the full region state without copying memory contents.
 * @param other Existing owner to move from.
 */
VirtualMemory::VirtualMemory(VirtualMemory&& other) noexcept
    : address_(std::exchange(other.address_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      allocated_(std::exchange(other.allocated_, 0)),
      writable_(std::exchange(other.writable_, false)) {
}

/**
 * @brief Release the previous pages and take an existing region.
 * @param other Source region.
 * @return This instance.
 */
VirtualMemory& VirtualMemory::operator=(VirtualMemory&& other) noexcept {
    if (this != &other) {
        Reset();
        address_   = std::exchange(other.address_, nullptr);
        size_      = std::exchange(other.size_, 0);
        allocated_ = std::exchange(other.allocated_, 0);
        writable_  = std::exchange(other.writable_, false);
    }
    return *this;
}

/**
 * @brief Release pages before destroying the owner.
 */
VirtualMemory::~VirtualMemory() {
    Reset();
}

/**
 * @brief Free a page range with the platform call that matches its allocation.
 */
void VirtualMemory::Reset() noexcept {
    if (address_) {
#ifdef _WIN32
        VirtualFree(address_, 0, MEM_RELEASE);
#else
        munmap(address_, allocated_);
#endif
    }
    address_   = nullptr;
    size_      = 0;
    allocated_ = 0;
    writable_  = false;
}

/**
 * @brief Return the host page size.
 * @return Page size in bytes, or zero when unavailable.
 */
std::size_t VirtualMemory::PageSize() noexcept {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const auto size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 0;
#endif
}

/**
 * @brief Round a requested extent to host pages and allocate a zero-filled private range.
 * @param bytes Positive logical size.
 * @return New memory region or a native or range error.
 */
Result<VirtualMemory, std::error_code> VirtualMemory::Allocate(std::size_t bytes) noexcept {
    using Allocation    = Result<VirtualMemory, std::error_code>;
    const auto pageSize = PageSize();
    if (bytes == 0 || pageSize == 0) {
        return Allocation::Failure(std::make_error_code(std::errc::invalid_argument));
    }

    // Check the page-rounded length before passing it to the native allocator.
    const auto tail      = bytes % pageSize;
    const auto allocated = CheckedAdd(bytes, tail ? pageSize - tail : 0);
    if (!allocated ||
        *allocated > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max())) {
        return Allocation::Failure(std::make_error_code(std::errc::value_too_large));
    }
    void* address = nullptr;
#ifdef _WIN32
    address = VirtualAlloc(nullptr, *allocated, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!address) {
        return Allocation::Failure(MemoryError());
    }
#elif defined(MAP_ANONYMOUS) || defined(MAP_ANON)
#ifdef MAP_ANONYMOUS
    constexpr int kAnonymous = MAP_ANONYMOUS;
#else
    constexpr int kAnonymous = MAP_ANON;
#endif
    address = mmap(nullptr, *allocated, PROT_READ | PROT_WRITE, MAP_PRIVATE | kAnonymous, -1, 0);
    if (address == MAP_FAILED) {
        return Allocation::Failure(MemoryError());
    }
    if (!address) {
        munmap(address, *allocated);
        return Allocation::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
#else
    return Allocation::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
    return Allocation::Success(VirtualMemory(address, bytes, *allocated));
}

/**
 * @brief Borrow the logical extent while the mapping is live.
 * @return Readable view.
 */
std::span<const std::uint8_t> VirtualMemory::Bytes() const noexcept {
    return {static_cast<const std::uint8_t*>(address_), size_};
}

/**
 * @brief Borrow the writable extent when native protection permits writes.
 * @return Writable bytes or no value.
 */
std::optional<std::span<std::uint8_t>> VirtualMemory::WritableBytes() noexcept {
    if (!writable_) {
        return std::nullopt;
    }
    return std::span(static_cast<std::uint8_t*>(address_), size_);
}

/**
 * @brief Change page protection and publish the new state only after native success.
 * @param writable True for read-write pages or false for read-only pages.
 * @return Native error or empty success code.
 */
std::error_code VirtualMemory::SetWritable(bool writable) noexcept {
    if (!address_) {
        return std::make_error_code(std::errc::bad_address);
    }
    if (writable == writable_) {
        return {};
    }
#ifdef _WIN32
    DWORD previous = 0;
    if (!VirtualProtect(
            address_, allocated_, writable ? PAGE_READWRITE : PAGE_READONLY, &previous)) {
        return MemoryError();
    }
#else
    if (mprotect(address_, allocated_, writable ? PROT_READ | PROT_WRITE : PROT_READ) != 0) {
        return MemoryError();
    }
#endif
    writable_ = writable;
    return {};
}

}  // namespace XOS::Common

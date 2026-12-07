/**
 * @file shared-memory-mapping.cc
 * @brief Manages the lifetime of a native shared-memory view.
 */

#include "shared-memory-mapping.h"

#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace XOS::Common {

/**
 * @brief Adopt an already established mapped view.
 * @param address Starting address of the region.
 * @param size Logical size.
 * @param writable Whether the view permits writes.
 */
SharedMemoryMapping::SharedMemoryMapping(void* address, std::size_t size, bool writable) noexcept
    : address_(address), size_(size), writable_(writable) {
}

/**
 * @brief Release the view.
 */
SharedMemoryMapping::~SharedMemoryMapping() {
    Reset();
}

/**
 * @brief Transfer the native address and access metadata.
 * @param other View to move from.
 */
SharedMemoryMapping::SharedMemoryMapping(SharedMemoryMapping&& other) noexcept
    : address_(std::exchange(other.address_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      writable_(std::exchange(other.writable_, false)) {
}

/**
 * @brief Unmap this view and transfer another view's ownership.
 * @param other View to move from.
 * @return This instance.
 */
SharedMemoryMapping& SharedMemoryMapping::operator=(SharedMemoryMapping&& other) noexcept {
    if (this != &other) {
        Reset();
        address_  = std::exchange(other.address_, nullptr);
        size_     = std::exchange(other.size_, 0);
        writable_ = std::exchange(other.writable_, false);
    }
    return *this;
}

/**
 * @brief Borrow bytes visible through the current mapping.
 * @return Readable view.
 */
std::span<const std::uint8_t> SharedMemoryMapping::Bytes() const noexcept {
    return {static_cast<const std::uint8_t*>(address_), size_};
}

/**
 * @brief Borrow bytes if the view was mapped with write permission.
 * @return Writable range, or no value when read-only.
 */
std::optional<std::span<std::uint8_t>> SharedMemoryMapping::WritableBytes() noexcept {
    if (!writable_) {
        return std::nullopt;
    }
    return std::span(static_cast<std::uint8_t*>(address_), size_);
}

/**
 * @brief Unmap a view independently of the underlying region handle.
 */
void SharedMemoryMapping::Reset() noexcept {
    if (!address_) {
        return;
    }
#ifdef _WIN32
    UnmapViewOfFile(address_);
#else
    munmap(address_, size_);
#endif
    address_  = nullptr;
    size_     = 0;
    writable_ = false;
}

}  // namespace XOS::Common

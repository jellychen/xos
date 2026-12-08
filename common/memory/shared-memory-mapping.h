/**
 * @file shared-memory-mapping.h
 * @brief Owns a mapped view of a shared-memory region.
 */

#ifndef COMMON_MEMORY_SHARED_MEMORY_MAPPING_H
#define COMMON_MEMORY_SHARED_MEMORY_MAPPING_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace XOS::Common {

class SharedMemoryRegion;

/**
 * @brief Move-only read-only or read-write view with an independent lifetime.
 * @details Mappings survive closure of the region handle. Callers synchronize concurrent
 *          accesses and release borrowed spans before the mapping is destroyed.
 */
class SharedMemoryMapping final {
public:

    /**
     * @brief Release the native mapped view.
     */
    ~SharedMemoryMapping();

    /**
     * @brief Transfer a mapped view without copying bytes.
     * @param other Mapping to move from.
     */
    SharedMemoryMapping(SharedMemoryMapping&& other) noexcept;

    /**
     * @brief Release an existing view and adopt another mapping.
     * @param other Mapping to move from.
     * @return This instance.
     */
    SharedMemoryMapping& operator=(SharedMemoryMapping&& other) noexcept;

    /**
     * @brief Borrow readable mapped bytes.
     * @return Readable range, empty if the mapping was moved from.
     */
    [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept;

    /**
     * @brief Borrow writable bytes when the OS mapping permits writes.
     * @return Writable range, or no value for a read-only or moved-from mapping.
     */
    [[nodiscard]] std::optional<std::span<std::uint8_t>> WritableBytes() noexcept;

private:

    friend class SharedMemoryRegion;

    /**
     * @brief Adopt a successful native mapping.
     * @param address Starting address.
     * @param size Logical byte length.
     * @param writable Whether the native mapping permits writes.
     */
    SharedMemoryMapping(void* address, std::size_t size, bool writable) noexcept;

    /**
     * @brief Unmap any owned view and clear this instance.
     */
    void Reset() noexcept;

    // These fields describe the mapped view and its access protection.

    /**
     * @brief Base address of the owned native mapping, null for an empty mapping.
     */
    void* address_ = nullptr;

    /**
     * @brief Number of mapped bytes exposed to the caller.
     */
    std::size_t size_ = 0;

    /**
     * @brief Whether the native view permits writes through this object.
     */
    bool writable_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_SHARED_MEMORY_MAPPING_H

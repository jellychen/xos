/**
 * @file virtual-memory.h
 * @brief Owns zero-initialized virtual pages with explicit protection.
 */

#ifndef COMMON_MEMORY_VIRTUAL_MEMORY_H
#define COMMON_MEMORY_VIRTUAL_MEMORY_H

#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Move-only owner of anonymous, page-aligned memory.
 * @details All views borrow this region. Synchronize access and discard writable views
 *          before changing page protection or destroying the owner.
 */
class VirtualMemory final {
public:

    /**
     * @brief Transfer ownership and clear the source region.
     * @param other Region to move from.
     */
    VirtualMemory(VirtualMemory&& other) noexcept;

    /**
     * @brief Release existing pages and take ownership of another region.
     * @param other Region to move from.
     * @return This instance.
     */
    VirtualMemory& operator=(VirtualMemory&& other) noexcept;

    /**
     * @brief Release all owned pages.
     */
    ~VirtualMemory();

    /**
     * @brief Query the native virtual memory page size.
     * @return Positive page size in bytes or zero when the host does not report it.
     */
    [[nodiscard]] static std::size_t PageSize() noexcept;

    /**
     * @brief Allocate zero-filled writable pages.
     * @param bytes Positive logical byte count. Native storage is rounded up to a page.
     * @return Owned region or a native allocation or range error.
     */
    [[nodiscard]] static Result<VirtualMemory, std::error_code> Allocate(
        std::size_t bytes) noexcept;

    /**
     * @brief Borrow the readable logical extent.
     * @return Readable span or an empty span for a moved-from region.
     */
    [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept;

    /**
     * @brief Borrow the writable logical extent if writes are permitted.
     * @return Writable span or no value for a protected or moved-from region.
     */
    [[nodiscard]] std::optional<std::span<std::uint8_t>> WritableBytes() noexcept;

    /**
     * @brief Set native page access for the entire region.
     * @param writable True to allow writes, false to make pages read-only.
     * @return Empty error code on success, or a native failure with former access retained.
     */
    [[nodiscard]] std::error_code SetWritable(bool writable) noexcept;

private:

    /**
     * @brief Adopt a writable region allocated by native APIs.
     * @param address Native page-aligned address.
     * @param bytes Logical length exposed by views.
     * @param allocated Page-rounded native length.
     */
    VirtualMemory(void* address, std::size_t bytes, std::size_t allocated) noexcept;

    /**
     * @brief Release the current native range and clear the owner.
     */
    void Reset() noexcept;

    // These fields track native ownership, logical length and the currently enforced access.

    /**
     * @brief Base address of the owned native allocation, null in the empty state.
     */
    void* address_ = nullptr;

    /**
     * @brief Requested byte length exposed through the public view.
     */
    std::size_t size_ = 0;

    /**
     * @brief Page-aligned allocation size used for protection changes and release.
     */
    std::size_t allocated_ = 0;

    /**
     * @brief Whether the allocated pages currently allow writes.
     */
    bool writable_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_VIRTUAL_MEMORY_H

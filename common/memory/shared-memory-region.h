/**
 * @file shared-memory-region.h
 * @brief Creates shared-memory regions and imports read-only capabilities.
 */

#ifndef COMMON_MEMORY_SHARED_MEMORY_REGION_H
#define COMMON_MEMORY_SHARED_MEMORY_REGION_H

#include "shared-memory-handle.h"
#include "shared-memory-mapping.h"
#include "../types/result.h"

#include <cstddef>
#include <filesystem>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Holds native capabilities for a fixed-size region that can be mapped in several processes.
 * @details Create() retains a local writable capability. It exports only a read-only capability.
 *          Use a trusted publisher and a native handle-transfer channel. Separate process
 *          synchronization is required to publish updates and coordinate reads.
 */
class SharedMemoryRegion final {
public:

    /**
     * @brief Allocate a zero-initialized, shareable region without a persistent path or name.
     * @param size Positive number of bytes to expose in mapped views.
     * @return Owned region or a size, allocation or operating-system error.
     * @throws std::bad_alloc If temporary path allocation fails.
     */
    [[nodiscard]] static Result<SharedMemoryRegion, std::error_code> Create(std::size_t size);

    /**
     * @brief Create an anonymous region using an app-owned directory for POSIX staging.
     * @param size Positive number of bytes to expose in mapped views.
     * @param stagingDirectory Existing private directory writable by the app.
     * @return Owned region, operation_not_supported if the platform cannot use a staging
     *         directory, or a size, allocation or operating-system error.
     * @throws std::bad_alloc If temporary path allocation fails.
     */
    [[nodiscard]] static Result<SharedMemoryRegion, std::error_code> Create(
        std::size_t                  size,
        const std::filesystem::path& stagingDirectory);

    /**
     * @brief Import a transferred capability without retaining write access.
     * @param handle Owned native handle received from a trusted publisher. Consumed on failure too.
     * @param size Positive region length obtained from the publisher's protocol.
     * @return Read-only region or an error for an unusable handle, size or protection.
     * @details Enforce the protocol's size limit before importing. The publisher must not resize
     *          an imported POSIX backing object while mappings exist.
     */
    [[nodiscard]] static Result<SharedMemoryRegion, std::error_code> ImportReadOnly(
        SharedMemoryHandle handle,
        std::size_t        size) noexcept;

    /**
     * @brief Transfer region capabilities without copying memory.
     * @param other Region to move from.
     */
    SharedMemoryRegion(SharedMemoryRegion&& other) noexcept;

    /**
     * @brief Release current capabilities and transfer another region's handles.
     * @param other Region to move from.
     * @return This instance.
     */
    SharedMemoryRegion& operator=(SharedMemoryRegion&& other) noexcept;

    /**
     * @brief Return the region's logical byte length.
     * @return Length, or zero if moved from.
     */
    [[nodiscard]] std::size_t Size() const noexcept;

    /**
     * @brief Duplicate a read-only native capability for transport to another process.
     * @return Non-inheritable local handle, or an error if duplication fails.
     */
    [[nodiscard]] Result<SharedMemoryHandle, std::error_code> DuplicateReadOnlyHandle()
        const noexcept;

    /**
     * @brief Create an OS-enforced read-only mapping.
     * @return Mapped view that survives closure of the region, or a native error.
     */
    [[nodiscard]] Result<SharedMemoryMapping, std::error_code> MapReadOnly() const noexcept;

    /**
     * @brief Create a writable view using the producer's local capability.
     * @return Writable mapping, permission_denied on imported regions, or another native error.
     */
    [[nodiscard]] Result<SharedMemoryMapping, std::error_code> MapWritable() const noexcept;

private:

    /**
     * @brief Allocate a region with the requested staging policy.
     * @param size Positive logical length in bytes.
     * @param stagingDirectory Private app directory, or null to use the platform default.
     * @return Owned region or a typed failure.
     */
    [[nodiscard]] static Result<SharedMemoryRegion, std::error_code> CreateImpl(
        std::size_t                  size,
        const std::filesystem::path* stagingDirectory);

    /**
     * @brief Acquire separate producer and read-only handles.
     * @param readOnly Handle used to map or duplicate read access.
     * @param writable Local write handle, empty for imports.
     * @param size Logical length in bytes.
     */
    SharedMemoryRegion(
        SharedMemoryHandle readOnly,
        SharedMemoryHandle writable,
        std::size_t        size) noexcept;

    /**
     * @brief Map the region with the requested native protection.
     * @param handle Native handle with sufficient rights.
     * @param writable Whether the view permits writes.
     * @return Mapping or a native error.
     */
    [[nodiscard]] Result<SharedMemoryMapping, std::error_code> Map(
        const SharedMemoryHandle& handle,
        bool                      writable) const noexcept;

    /**
     * @brief Capability that can be duplicated for transport.
     */
    SharedMemoryHandle read_only_;

    /**
     * @brief Local-only capability for mapping writable pages.
     */
    SharedMemoryHandle writable_;

    /**
     * @brief Logical byte count sent separately as transport metadata.
     */
    std::size_t size_;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_SHARED_MEMORY_REGION_H

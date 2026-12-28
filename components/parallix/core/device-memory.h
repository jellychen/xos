/**
 * @file device-memory.h
 * @brief Hold a native allocation and the logical range used for validation.
 */

#ifndef PARALLIX_CORE_DEVICE_MEMORY_H
#define PARALLIX_CORE_DEVICE_MEMORY_H

#include "resident-context.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>

namespace XOS::Parallix::Detail {

/**
 * @brief Own device or CPU memory without exposing platform headers to users.
 */
struct DeviceMemory {
    /**
     * @brief Allocate uninitialized storage shared by a computer and its derived arrays.
     * @param context Owning device queue and native allocator.
     * @param size Number of floats, zero for empty storage.
     * @return One retained native or host allocation.
     * @throws std::invalid_argument On a size or device limit violation.
     * @throws std::runtime_error For device allocation failure.
     */
    [[nodiscard]] static std::shared_ptr<DeviceMemory> Allocate(
        const std::shared_ptr<ResidentContext>& context,
        std::size_t                             size);

    /**
     * @brief Unique submission context, shared by copied computer handles.
     */
    std::shared_ptr<ResidentContext> owner_;

    /**
     * @brief Type-erased CPU allocation or native device object with its own deleter.
     */
    std::shared_ptr<void> resource_;

    /**
     * @brief Optional CPU mapping. Only access its contents after retiring GPU writes.
     */
    std::span<float> elements_;

    /**
     * @brief Logical float count even when the device exposes no persistent mapping.
     */
    std::size_t size_ = 0;

    /**
     * @brief Shared mutation counter for all views, updated on submission without a GPU wait.
     */
    mutable std::atomic<std::uint64_t> version_{0};

    /**
     * @brief Populate an idle array while holding the submission lock.
     * @param values Host source of exactly the allocation size.
     * @throws std::runtime_error On a failed driver transfer.
     */
    void Write(std::span<const float> values) const;

    /**
     * @brief Fetch an idle array while holding the submission lock.
     * @param result Host destination of exactly the allocation size.
     * @throws std::runtime_error On a failed driver transfer.
     */
    void Read(std::span<float> result) const;
};

}  // namespace XOS::Parallix::Detail

#endif

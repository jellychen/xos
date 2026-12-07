/**
 * @file memory-info.h
 * @brief Reports physical memory and any additional system memory counters.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_MEMORY_INFO_H
#define NXR_PLATFORM_BACKEND_SYSTEM_MEMORY_INFO_H

#include <cstdint>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Reports system-wide memory in bytes. Missing counters are left empty.
 */
struct MemoryInfo {
    /**
     * @brief Installed or usable physical memory, in bytes.
     */
    std::uint64_t total_bytes_ = 0;
    /**
     * @brief Estimated memory available for new allocations, in bytes, when reported.
     */
    std::optional<std::uint64_t> available_bytes_;
    /**
     * @brief Physical memory that is not currently assigned to a use.
     */
    std::optional<std::uint64_t> free_bytes_;
    /**
     * @brief Physical memory unavailable for new allocations, estimated as total minus available.
     */
    std::optional<std::uint64_t> used_bytes_;
    /**
     * @brief Native virtual memory page size.
     */
    std::optional<std::uint64_t> page_size_bytes_;
    /**
     * @brief Hardware-installed RAM when separately reported by firmware.
     */
    std::optional<std::uint64_t> installed_bytes_;
    /**
     * @brief Filesystem or system cache using the native provider's accounting.
     */
    std::optional<std::uint64_t> cached_bytes_;
    /**
     * @brief Block device buffers when reported separately from the file cache.
     */
    std::optional<std::uint64_t> buffers_bytes_;
    /**
     * @brief Recently used physical pages.
     */
    std::optional<std::uint64_t> active_bytes_;
    /**
     * @brief Physical pages on the native inactive lists.
     */
    std::optional<std::uint64_t> inactive_bytes_;
    /**
     * @brief Nonpageable wired physical memory.
     */
    std::optional<std::uint64_t> wired_bytes_;
    /**
     * @brief Physical memory occupied by the compressor.
     */
    std::optional<std::uint64_t> compressed_bytes_;
    /**
     * @brief Total swap space.
     */
    std::optional<std::uint64_t> swap_total_bytes_;
    /**
     * @brief Unused swap space.
     */
    std::optional<std::uint64_t> swap_free_bytes_;
    /**
     * @brief System-wide committed virtual memory.
     */
    std::optional<std::uint64_t> committed_bytes_;
    /**
     * @brief System-wide commit limit when provided.
     */
    std::optional<std::uint64_t> commit_limit_bytes_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_MEMORY_INFO_H

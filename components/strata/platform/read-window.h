/**
 * @file read-window.h
 * @brief Exclusive, bounded host-file mapping with no externally borrowed pointers.
 */

#ifndef STRATA_PLATFORM_READ_WINDOW_H
#define STRATA_PLATFORM_READ_WINDOW_H

#include <cstdint>

namespace XOS::Strata::Platform {

/**
 * @brief One optional view shared by payload reads and immutable metadata page misses.
 */
struct ReadWindow {
    /**
     * @brief Current host address, aligned file offset and valid length in bytes.
     */
    void*        address_ = nullptr;
    std::int64_t offset_ = 0, length_ = 0;

    /**
     * @brief Maximum mapped bytes. Zero always selects ordinary reads.
     */
    std::int64_t limit_ = 0;

    /**
     * @brief Map a new read-only range without extending the file or taking ownership.
     * @param handle Borrowed descriptor or Windows HANDLE.
     * @param offset Requested physical starting byte.
     * @param count Number of requested bytes.
     * @param size Current host file length protected by the volume lock.
     * @return False if a verified range cannot be mapped.
     */
    [[nodiscard]] bool
    Map(std::intptr_t handle, std::int64_t offset, int count, std::int64_t size) noexcept;

    /**
     * @brief Release the view before any native write, truncate, unlock or close.
     * @return False if the platform failed to unmap an active view.
     */
    [[nodiscard]] bool Release() noexcept;
};

}

#endif

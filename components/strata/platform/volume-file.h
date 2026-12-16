/**
 * @file volume-file.h
 * @brief Native host file for a LOG-only build with no embedded SQLite runtime.
 */

#ifndef STRATA_PLATFORM_VOLUME_FILE_H
#define STRATA_PLATFORM_VOLUME_FILE_H

#include <cstdint>

namespace XOS::Strata::Platform {

/**
 * @brief Exclusive main file owned by the container from Open until Close.
 * @details Calls are serialized by the volume. The mapping layer borrows handle_.
 */
struct VolumeFile {
    /**
     * @brief Open an ordinary file, creating it when missing, and exclude other owners.
     * @param path Absolute UTF-8 host path.
     * @param create Allow a missing file to be created only for ordinary engine opens.
     * @return Zero on success or a positive errno. Failure leaves no handle open.
     */
    [[nodiscard]] int Open(const char* path, bool create = true) noexcept;

    /**
     * @brief Release the exclusive lock by closing its owner.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Close() noexcept;

    /**
     * @brief Read bytes at a physical offset, retrying interrupted transfers.
     * @param output Destination with room for count bytes.
     * @param count Number of bytes requested.
     * @param offset Nonnegative physical byte position.
     * @return Bytes read, fewer than count only at EOF, or a negative errno.
     */
    [[nodiscard]] int Read(void* output, int count, std::int64_t offset) const noexcept;

    /**
     * @brief Write the entire physical range before reporting success.
     * @param input Borrowed source bytes.
     * @param count Number of bytes to store.
     * @param offset Nonnegative physical byte position.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Write(const void* input, int count, std::int64_t offset) const noexcept;

    /**
     * @brief Synchronize file data and length before publishing a new root.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Sync() const noexcept;

    /**
     * @brief Set the physical file length after validating both committed streams.
     * @param length Desired size in bytes.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Truncate(std::int64_t length) const noexcept;

    /**
     * @brief Inspect physical EOF without changing any logical stream position.
     * @return Length in bytes or minus one on failure.
     */
    [[nodiscard]] std::int64_t Size() const noexcept;

    /**
     * @brief Owned descriptor or platform handle, minus one when closed.
     */
    std::intptr_t handle_ = -1;

#ifdef __APPLE__
    /**
     * @brief Order outstanding payload before the next root write. Always follow with Sync.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Order() const noexcept;

    /**
     * @brief Use device ordering only for a local non-removable APFS volume.
     */
    bool ordered_ = false;

    /**
     * @brief Known existing range of the exclusively locked file, used only to skip size queries.
     */
    mutable std::int64_t extent_ = 0;
#endif
};

}

#endif

/**
 * @file temporary-directory.h
 * @brief Manages an exclusively reserved temporary directory.
 */

#ifndef COMMON_FILES_TEMPORARY_DIRECTORY_H
#define COMMON_FILES_TEMPORARY_DIRECTORY_H

#include "../types/result.h"

#include <filesystem>
#include <string_view>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Move-only ownership of a temporary directory and its contents.
 * @details Use a trusted parent directory. Destruction attempts cleanup automatically.
 */
class TemporaryDirectory final {
public:

    /**
     * @brief Transfer responsibility for deleting the directory.
     * @param other Previous owner.
     */
    TemporaryDirectory(TemporaryDirectory&& other) noexcept;

    /**
     * @brief Attempt to remove any owned directory and its contents.
     */
    ~TemporaryDirectory();

    /**
     * @brief Create an exclusive directory beneath a writable temporary root.
     * @details Unusable environment overrides are skipped when selecting the root.
     * @return New owner or a system error.
     * @throws std::bad_alloc If path storage cannot be allocated.
     */
    [[nodiscard]] static Result<TemporaryDirectory, std::error_code> Create();

    /**
     * @brief Create an exclusive directory beneath a supplied parent.
     * @param parent Existing trusted directory.
     * @return New owner or a system error.
     * @throws std::bad_alloc If path storage cannot be allocated.
     */
    [[nodiscard]] static Result<TemporaryDirectory, std::error_code> Create(
        const std::filesystem::path& parent);

    /**
     * @brief Reserve a directory with caller-defined naming and cleanup behavior.
     * @param parent Existing trusted directory.
     * @param prefix Borrowed filename prefix.
     * @param suffix Borrowed filename suffix.
     * @param deleteOnDestruction Remove the entry when the owner is destroyed.
     * @param ignoreCleanupErrors Suppress errors returned by Remove().
     * @return Directory owner or a system error.
     */
    [[nodiscard]] static Result<TemporaryDirectory, std::error_code> Create(
        const std::filesystem::path& parent,
        std::string_view             prefix,
        std::string_view             suffix,
        bool                         deleteOnDestruction = true,
        bool                         ignoreCleanupErrors = false);

    /**
     * @brief Borrow the owned absolute directory path.
     * @return Path reference valid while the owner is unchanged.
     */
    [[nodiscard]] const std::filesystem::path& Path() const noexcept;

    /**
     * @brief Transfer the directory and its cleanup responsibility.
     * @return Previously owned path or an empty path.
     */
    [[nodiscard]] std::filesystem::path Release() noexcept;

    /**
     * @brief Remove the directory, retaining ownership on failure.
     * @return Empty error code when removal succeeds or nothing is owned.
     */
    [[nodiscard]] std::error_code Remove() noexcept;

private:

    /**
     * @brief Adopt an already created directory.
     * @param path Absolute path of the directory.
     */
    explicit TemporaryDirectory(std::filesystem::path&& path) noexcept;

    /**
     * @brief Owned path, empty after release or successful removal.
     */
    std::filesystem::path path_;

    /**
     * @brief Cleanup policy retained after moves.
     */
    bool delete_on_destruction_ = true;

    /**
     * @brief Whether cleanup suppresses errors when removing the owned tree.
     */
    bool ignore_cleanup_errors_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_TEMPORARY_DIRECTORY_H

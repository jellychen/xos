/**
 * @file temporary-path.h
 * @brief Generates staging names for exclusive native creation.
 */

#ifndef COMMON_FILES_TEMPORARY_PATH_H
#define COMMON_FILES_TEMPORARY_PATH_H

#include "../types/result.h"

#include <filesystem>
#include <string_view>
#include <system_error>

namespace XOS::Common::Detail {

/**
 * @brief Number of collisions to tolerate before reporting a staging creation failure.
 */
inline constexpr unsigned int kTemporaryPathAttempts = 64;

/**
 * @brief Generate a candidate path to create exclusively.
 * @param parent Absolute parent directory.
 * @return Candidate for exclusive creation or a random-source error.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> NextTemporaryPath(
    const std::filesystem::path& parent);

/**
 * @brief Generate a candidate name from a prefix, random identifier and suffix.
 * @param parent Parent directory for exclusive creation.
 * @param prefix Borrowed prefix, with no path separators or native terminator.
 * @param suffix Borrowed suffix, with the same constraints as prefix.
 * @return Candidate, invalid_argument for an invalid name or an entropy error.
 */
[[nodiscard]] Result<std::filesystem::path, std::error_code> NextTemporaryPath(
    const std::filesystem::path& parent,
    std::string_view             prefix,
    std::string_view             suffix);

}  // namespace XOS::Common::Detail

#endif  // COMMON_FILES_TEMPORARY_PATH_H

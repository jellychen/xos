/**
 * @file posix-directories.h
 * @brief Declares conventional Unix home and XDG directory resolution.
 */

#ifndef NXR_PLATFORM_BACKEND_GENERIC_POSIX_DIRECTORIES_H
#define NXR_PLATFORM_BACKEND_GENERIC_POSIX_DIRECTORIES_H

#include "../../backend.h"

namespace XOS::Platform::Internal {

/**
 * @brief Resolves an absolute XDG override or its conventional home-relative location.
 * @param variable Environment key containing the XDG base.
 * @param relative Fallback relative to the Unix home directory.
 * @return Absolute directory or an empty path when no base is available.
 */
[[nodiscard]] std::filesystem::path PosixDirectoryBase(const char* variable, const char* relative);

/**
 * @brief Resolves a home, XDG user directory, or application storage on Unix targets.
 * @param directory Portable directory kind.
 * @param appId Application identifier for per-app paths.
 * @return Absolute path or a portable support or availability error.
 */
[[nodiscard]] Result<std::filesystem::path> ResolvePosixDirectory(
    Directory        directory,
    std::string_view appId);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_GENERIC_POSIX_DIRECTORIES_H

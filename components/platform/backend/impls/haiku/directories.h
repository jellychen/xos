/**
 * @file directories.h
 * @brief Declares native user directory resolution for Haiku.
 */

#ifndef NXR_PLATFORM_BACKEND_HAIKU_DIRECTORIES_H
#define NXR_PLATFORM_BACKEND_HAIKU_DIRECTORIES_H

#include "../../result.h"

#include <filesystem>

namespace XOS::Platform::Internal {

/**
 * @brief Resolves the current Tracker desktop on the boot volume.
 * @return Absolute directory path or a native access or availability error.
 */
[[nodiscard]] Result<std::filesystem::path> TrackerDesktop();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_HAIKU_DIRECTORIES_H

/**
 * @file system-support.h
 * @brief Declares the video support query.
 */

#ifndef XOS_VIDEO_SYSTEM_SUPPORT_H
#define XOS_VIDEO_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Video {

/**
 * @brief Query the video capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Video

#endif  // XOS_VIDEO_SYSTEM_SUPPORT_H

/**
 * @file system-support.h
 * @brief Declares the audio support query.
 */

#ifndef XOS_AUDIO_SYSTEM_SUPPORT_H
#define XOS_AUDIO_SYSTEM_SUPPORT_H

#include <common/types/system-support.h>

namespace XOS::Audio {

/**
 * @brief Query the audio capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Audio

#endif  // XOS_AUDIO_SYSTEM_SUPPORT_H

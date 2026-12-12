/**
 * @file system-support.h
 * @brief Provides a device-free startup check for playback and editing.
 */

#ifndef XOS_AV_SYSTEM_SUPPORT_H
#define XOS_AV_SYSTEM_SUPPORT_H

#include "audio/system-support.h"
#include "video/system-support.h"

namespace XOS::AV {

/**
 * @brief Check the linked AV backend without opening media or initializing a device.
 * @return Unsupported without a media backend, partial when native sound is unavailable,
 * or supported. QueryCapabilities() lists codec and accelerator features separately.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::AV

#endif

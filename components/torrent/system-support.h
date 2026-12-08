/**
 * @file system-support.h
 * @brief Declares the BitTorrent support query.
 */

#ifndef XOS_TORRENT_SYSTEM_SUPPORT_H
#define XOS_TORRENT_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Torrent {

/**
 * @brief Query the BitTorrent capabilities of the current system and build.
 * @return The component's system support level.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Torrent

#endif  // XOS_TORRENT_SYSTEM_SUPPORT_H

/**
 * @file system-support.cc
 * @brief Reports the availability of the BitTorrent client.
 */

#include "system-support.h"

namespace XOS::Torrent {

/**
 * @brief Report support for the BitTorrent client and its native sockets.
 * @return Support for the backend selected by the target build.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_TORRENT_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Torrent

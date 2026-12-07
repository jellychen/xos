/**
 * @file system-support.cc
 * @brief Reports the availability of the BitTorrent client.
 */

#include "system-support.h"

namespace XOS::Torrent {

/**
 * @brief Report support for the BitTorrent client and its native sockets.
 * @return Full support on targets with Winsock or POSIX sockets.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Torrent

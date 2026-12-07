/**
 * @file settings.h
 * @brief Configures socket binding and concurrency limits for a BitTorrent client.
 */

#ifndef XOS_TORRENT_SETTINGS_H
#define XOS_TORRENT_SETTINGS_H

#include "peer.h"

#include <cstddef>

namespace XOS::Torrent {

/**
 * @brief Shared settings for a session and its transfers.
 */
struct Settings {
    /**
     * @brief Local TCP endpoint. An empty address uses a dual-stack wildcard where available,
     *        and port zero lets the operating system choose the port.
     */
    Peer listen_;

    /** @brief Enables tracker-based peer discovery. */
    bool enable_trackers_ = true;

    /** @brief Maximum simultaneous peer downloads per transfer. */
    std::size_t download_peers_ = 8;

    /** @brief Maximum simultaneous inbound connections for this client. */
    std::size_t upload_peers_ = 32;

    /** @brief Maximum simultaneous active downloads for this client. */
    std::size_t active_downloads_ = 8;
};

}

#endif

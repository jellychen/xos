/**
 * @file settings.h
 * @brief Configures socket binding and concurrency limits for a BitTorrent client.
 */

#ifndef XOS_TORRENT_SETTINGS_H
#define XOS_TORRENT_SETTINGS_H

#include "peer.h"

#include <cstddef>
#include <vector>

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

    /**
     * @brief Enables tracker-based peer discovery.
     */
    bool enable_trackers_ = true;

    /**
     * @brief Enables read-only Mainline DHT peer lookup for public swarms.
     */
    bool enable_dht_ = true;

    /**
     * @brief Initial DHT nodes. DNS names and numeric addresses are accepted.
     */
    std::vector<Peer> dht_bootstrap_ = {
        { "router.bittorrent.com", 6881},
        {   "router.utorrent.com", 6881},
        {"dht.transmissionbt.com", 6881}
    };

    /**
     * @brief Maximum simultaneous peer downloads per transfer.
     */
    std::size_t download_peers_ = 8;

    /**
     * @brief Maximum simultaneous inbound connections for this client.
     */
    std::size_t upload_peers_ = 32;

    /**
     * @brief Maximum simultaneous active downloads. Further submissions wait in the client queue.
     */
    std::size_t active_downloads_ = 8;
};

}

#endif

/**
 * @file dht.h
 * @brief Performs bounded read-only peer lookups on the Mainline DHT.
 */

#ifndef XOS_TORRENT_DHT_H
#define XOS_TORRENT_DHT_H

#include "digest.h"
#include "peer.h"

#include <atomic>
#include <span>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Iteratively searches Mainline DHT nodes for a v1 swarm.
 * @param hash Swarm info hash.
 * @param nodeId Random session node id.
 * @param bootstrap Initial hosts or numeric addresses.
 * @param stop Transfer cancellation flag.
 * @return Discovered IPv4 or IPv6 peers.
 */
[[nodiscard]] std::vector<Peer> LookupDht(
    const Digest&           hash,
    const Digest&           nodeId,
    std::span<const Peer>   bootstrap,
    const std::atomic_bool& stop);

}

#endif

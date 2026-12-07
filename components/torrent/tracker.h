/**
 * @file tracker.h
 * @brief Discovers peers through HTTP and UDP tracker announces.
 */

#ifndef XOS_TORRENT_TRACKER_H
#define XOS_TORRENT_TRACKER_H

#include "digest.h"
#include "peer.h"

#include <atomic>
#include <cstdint>
#include <string_view>
#include <vector>

namespace XOS::Torrent::Detail {

/** @brief Values shared by BEP 3 and BEP 15 announce requests. */
struct Announce {
    /** @brief Swarm id on the wire. */
    const Digest& hash_;
    /** @brief Client's peer id. */
    const Digest& peer_;
    /** @brief Local inbound port. */
    std::uint16_t port_;
    /** @brief Payload bytes still missing. */
    std::uint64_t left_;
};

/**
 * @brief Announces to a tracker using HTTP or UDP and returns its peers.
 * @param url HTTP or UDP tracker URL.
 * @param state Values sent to the tracker.
 * @param stop Transfer cancellation signal.
 * @return Discovered TCP peer endpoints.
 */
[[nodiscard]] std::vector<Peer>
Discover(std::string_view url, const Announce& state, const std::atomic_bool& stop);

}

#endif

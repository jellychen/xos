/**
 * @file peer.h
 * @brief Defines an explicit BitTorrent peer endpoint.
 */

#ifndef XOS_TORRENT_PEER_H
#define XOS_TORRENT_PEER_H

#include <cstdint>
#include <string>

namespace XOS::Torrent {

/**
 * @brief A peer to try in addition to the peers discovered by the protocol.
 */
struct Peer {
    /**
     * @brief Numeric IPv4 or IPv6 address, without square brackets.
     */
    std::string address_;

    /**
     * @brief Nonzero TCP or uTP port.
     */
    std::uint16_t port_ = 0;
};

}

#endif

/**
 * @file peer-address.h
 * @brief Declares the address and identity needed for a direct peer connection.
 */

#ifndef XOS_NET_P2P_PEER_ADDRESS_H
#define XOS_NET_P2P_PEER_ADDRESS_H

#include "endpoint-id.h"

#include <cstdint>
#include <string>

namespace XOS::NetP2p {

/**
 * @brief Holds the expected public key and UDP address of a reachable peer.
 */
struct PeerAddress {
    /**
     * @brief Ed25519 endpoint identifier to authenticate.
     */
    EndpointId id_;

    /**
     * @brief Numeric IPv4 or unscoped IPv6 address without brackets.
     */
    std::string ip_;

    /**
     * @brief Nonzero peer UDP port in host byte order.
     */
    std::uint16_t port_ = 0;
};

}  // namespace XOS::NetP2p

#endif

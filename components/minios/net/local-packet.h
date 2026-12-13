/**
 * @file local-packet.h
 * @brief Deferred delivery storage for one local IPv4 transport packet.
 */

#ifndef MINIOS_NET_LOCAL_PACKET_H
#define MINIOS_NET_LOCAL_PACKET_H

#include "net/ipv4.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Transport packet addressed to the same system.
 */
struct LocalPacket {
    /**
     * @brief Host-order source address.
     */
    uint32_t source_;

    /**
     * @brief Host-order destination address.
     */
    uint32_t destination_;

    /**
     * @brief Valid bytes in payload.
     */
    size_t length_;

    /**
     * @brief IPv4 protocol number.
     */
    uint8_t protocol_;

    /**
     * @brief Transport header and contents.
     */
    uint8_t payload_[kIpv4Payload];
};

}  // namespace XOS::MiniOS::Detail

#endif

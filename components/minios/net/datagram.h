/**
 * @file datagram.h
 * @brief One bounded packet queued for a userspace datagram socket.
 */

#ifndef MINIOS_NET_DATAGRAM_H
#define MINIOS_NET_DATAGRAM_H

#include "net/udp.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Received datagram storage owned by its socket queue.
 */
struct Datagram {
    /**
     * @brief Sending address and port.
     */
    Endpoint source_;

    /**
     * @brief Next unread packet in arrival order.
     */
    Datagram* next_;

    /**
     * @brief Payload length in bytes.
     */
    size_t length_;

    /**
     * @brief Decoded UDP payload.
     */
    uint8_t bytes_[kUdpPayload];
};

}  // namespace XOS::MiniOS::Detail

#endif

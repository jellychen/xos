/**
 * @file packet.h
 * @brief Input events delivered by a transport to the memberlist engine.
 */

#ifndef XOS_MEMBERLIST_PACKET_H
#define XOS_MEMBERLIST_PACKET_H

#include "address.h"
#include "backend-types.h"

#include <system_error>

namespace XOS::Memberlist {

/**
 * @brief Owns a datagram or one fragment of a stream.
 */
struct Packet {
    /**
     * @brief Kind, remote endpoint, and stream identifier for the packet.
     */
    PacketKind kind_;
    Address    from_;
    StreamId   stream_ = 0;

    /**
     * @brief Datagram or newly available stream bytes.
     */
    Bytes bytes_;

    /**
     * @brief Optional transport failure for a CLOSED event. Zero indicates EOF.
     */
    std::error_code error_{};
};

}

#endif

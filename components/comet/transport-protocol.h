/**
 * @file transport-protocol.h
 * @brief Selects the native transport for a Comet endpoint.
 */

#ifndef XOS_COMET_TRANSPORT_PROTOCOL_H
#define XOS_COMET_TRANSPORT_PROTOCOL_H

namespace XOS::Comet {

/**
 * @brief Both endpoints of a connection use the same transport.
 */
enum class TransportProtocol {
    /**
     * @brief Ordered reliable TCP stream.
     */
    TCP,
    /**
     * @brief Ordered reliable KCP stream carried over UDP.
     */
    KCP,
};

}  // namespace XOS::Comet

#endif

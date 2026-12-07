/**
 * @file port-protocol.h
 * @brief Identifies the transport whose local port is inspected.
 */

#ifndef NXR_OS_PORT_PROTOCOL_H
#define NXR_OS_PORT_PROTOCOL_H

namespace XOS::OS {

/**
 * @brief TCP and UDP have independent local port namespaces.
 */
enum class PortProtocol {
    TCP,  ///< Transmission Control Protocol.
    UDP,  ///< User Datagram Protocol.
};

}  // namespace XOS::OS

#endif  // NXR_OS_PORT_PROTOCOL_H

/**
 * @file transport.h
 * @brief Defines the ordered asynchronous byte stream supplied by TCP and KCP.
 */

#ifndef XOS_COMET_BACKEND_TRANSPORT_H
#define XOS_COMET_BACKEND_TRANSPORT_H

#include "uv/loop.h"
#include "../protocol/wire.h"

namespace XOS::Comet::Detail {

/**
 * @brief Receives transport transitions on the I/O worker.
 */
class TransportObserver {
public:

    /**
     * @brief Allocate a new, never-reused incoming connection ID.
     * @return Generation to use for the incoming peer.
     */
    virtual std::uint64_t NextId() noexcept = 0;

    /**
     * @brief Report an accepted or connected transport.
     * @param id Connection generation.
     * @param localPort Actual local port.
     * @param peerPort Actual remote port.
     */
    virtual void Connected(std::uint64_t id, std::uint16_t localPort, std::uint16_t peerPort) = 0;

    /**
     * @brief Deliver a contiguous stream fragment.
     * @param id Connection generation.
     * @param bytes Borrowed input bytes valid during this call.
     */
    virtual void Receive(std::uint64_t id, std::string_view bytes) = 0;

    /**
     * @brief Report a transport operation failure.
     * @param id A connection, or zero for a recoverable listener error.
     * @param status Native status code.
     */
    virtual void Failed(std::uint64_t id, int status) = 0;

    /**
     * @brief Signal that the last tracked connection has finished closing.
     */
    virtual void TransportDrained() noexcept {
    }

protected:

    /**
     * @brief Observers are borrowed and destroyed by their owners.
     */
    ~TransportObserver() = default;
};

}  // namespace XOS::Comet::Detail

#endif

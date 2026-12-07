/**
 * @file websocket-operation.h
 * @brief An outgoing WebSocket frame and its completion state.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPERATION_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPERATION_H

#include "../../core/payload-reservation.h"

#include <chrono>
#include <cstddef>
#include <future>
#include <optional>
#include <string>

namespace Net::Detail {

/**
 * @brief A queued frame with an absolute deadline and a completion promise.
 */
struct WebSocketOperation {
    /**
     * @brief libcurl frame flags for the outgoing WebSocket operation.
     */
    unsigned int flags_;

    /**
     * @brief Shared allowance for payload retained until the operation completes.
     */
    std::optional<PayloadReservation> reservation_;

    /**
     * @brief Owned bytes still needed to complete the outgoing frame.
     */
    std::string payload_;

    /**
     * @brief Absolute operation deadline on the monotonic clock.
     */
    std::chrono::steady_clock::time_point deadline_;

    /**
     * @brief Promise resolved when the frame or its acknowledgement completes.
     */
    std::promise<void> result_;

    /**
     * @brief Number of payload bytes accepted by libcurl.
     */
    std::size_t sent_ = 0;

    /**
     * @brief Whether transmission of the frame has begun.
     */
    bool started_ = false;

    /**
     * @brief Return capacity after freeing the payload and before publishing completion.
     */
    void ReleasePayload() noexcept {
        std::string{}.swap(payload_);
        reservation_.reset();
    }
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPERATION_H

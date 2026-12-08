/**
 * @file callback-pool.h
 * @brief Provides per-protocol admission to the shared Net callback thread.
 */

#ifndef NXR_NET_DETAIL_CALLBACK_POOL_H
#define NXR_NET_DETAIL_CALLBACK_POOL_H

#include "payload-reservation.h"

#include <cstddef>
#include <functional>

namespace Net::Detail {

/**
 * @brief Tracks one protocol's retained callback payloads and posts to the shared dispatcher.
 */
class CallbackPool final {
public:

    /**
     * @brief Access the callback admission budget for HTTP responses.
     * @return Borrowed process-wide HTTP callback state.
     */
    static CallbackPool& Http();

    /**
     * @brief Access the callback admission budget for WebSocket events.
     * @return Borrowed process-wide WebSocket callback state.
     */
    static CallbackPool& WebSocket();

    /**
     * @brief Access the shared dispatcher for packet capture.
     * @return Borrowed process-wide capture callback state.
     */
    static CallbackPool& Capture();

    /**
     * @brief Access SSDP callback dispatch through the shared worker.
     * @return Borrowed process-wide SSDP callback state.
     */
    static CallbackPool& Ssdp();

    /**
     * @brief Access the shared dispatcher and payload budget for operation completions.
     */
    static CallbackPool& Operations();

    /**
     * @brief Create an empty reservation against this protocol's callback budget.
     * @return Reservation that releases any charged bytes on destruction.
     */
    [[nodiscard]] PayloadReservation MakePayloadReservation() noexcept;

    /**
     * @brief Reserve space for callback payload data before dispatch.
     * @param bytes Number of retained payload bytes to reserve.
     * @return True when the budget accepts the reservation.
     */
    [[nodiscard]] bool TryReservePayload(std::size_t bytes) noexcept;

    /**
     * @brief Return space previously reserved for callback data.
     * @param bytes Number of retained payload bytes released.
     */
    void ReleasePayload(std::size_t bytes) noexcept;

    /**
     * @brief Queue work on the common serial Net callback thread.
     * @param task Owned application callback work item.
     * @throws Error If the dispatcher is shutting down.
     * @throws std::bad_alloc If work cannot be queued.
     */
    void Post(std::function<void()> task);

private:

    /**
     * @brief Payload bytes held by queued and executing callbacks from this protocol.
     */
    PayloadBudget payload_budget_{64 * 1024 * 1024};
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_CALLBACK_POOL_H

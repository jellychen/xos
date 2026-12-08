/**
 * @file payload-reservation.h
 * @brief Returns a transfer's buffered payload allowance on destruction.
 */

#ifndef NXR_NET_DETAIL_PAYLOAD_RESERVATION_H
#define NXR_NET_DETAIL_PAYLOAD_RESERVATION_H

#include "payload-budget.h"

#include <utility>

namespace Net::Detail {

/**
 * @brief Owns the shared-budget allowance for one operation's buffered payload.
 */
class PayloadReservation final {
public:

    /**
     * @brief Associate an empty reservation with a shared budget.
     * @param budget Byte budget that outlives the reservation.
     */
    explicit PayloadReservation(PayloadBudget& budget) noexcept : budget_(budget) {
    }

    /**
     * @brief Transfer responsibility for returning charged bytes.
     * @param other Reservation to empty.
     */
    PayloadReservation(PayloadReservation&& other) noexcept
        : budget_(other.budget_), bytes_(std::exchange(other.bytes_, 0)) {
    }

    /**
     * @brief Return any bytes still charged to the shared budget.
     */
    ~PayloadReservation() {
        Reset();
    }

    /**
     * @brief Disallow copying ownership of an existing reservation.
     * @param other Reservation that cannot be copied.
     */
    PayloadReservation(const PayloadReservation& other) = delete;

    /**
     * @brief Disallow replacing an existing reservation by copying another one.
     * @param other Reservation that cannot be copied.
     */
    PayloadReservation& operator=(const PayloadReservation& other) = delete;

    /**
     * @brief Extend the reservation before buffering more bytes.
     * @param bytes Additional payload size in bytes.
     * @return True if the full amount was reserved.
     */
    [[nodiscard]] bool TryAdd(std::size_t bytes) noexcept {
        if (!budget_.TryReserve(bytes)) {
            return false;
        }
        bytes_ += bytes;
        return true;
    }

    /**
     * @brief Transfer part of this reservation to a separate owner without changing the budget.
     * @param bytes Part of the already reserved capacity.
     * @return Reservation responsible for returning the requested part.
     * @pre This reservation holds at least bytes units.
     */
    [[nodiscard]] PayloadReservation Split(std::size_t bytes) noexcept {
        PayloadReservation child(budget_);
        child.bytes_ = bytes;
        bytes_ -= bytes;
        return child;
    }

    /**
     * @brief Return a portion of the reservation after delivering or discarding data.
     * @param bytes Previously reserved bytes to return.
     */
    void Release(std::size_t bytes) noexcept {
        bytes_ -= bytes;
        budget_.Release(bytes);
    }

    /**
     * @brief Return all bytes still associated with this reservation.
     */
    void Reset() noexcept {
        budget_.Release(std::exchange(bytes_, 0));
    }

private:

    /**
     * @brief Budget shared across operations.
     */
    PayloadBudget& budget_;

    /**
     * @brief Outstanding bytes owned by this reservation.
     */
    std::size_t bytes_ = 0;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_PAYLOAD_RESERVATION_H

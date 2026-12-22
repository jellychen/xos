/**
 * @file payload-budget.h
 * @brief Thread-safe admission budget for buffered network payloads.
 */

#ifndef NXR_NET_DETAIL_PAYLOAD_BUDGET_H
#define NXR_NET_DETAIL_PAYLOAD_BUDGET_H

#include <atomic>
#include <cstddef>

namespace Net::Detail {

/**
 * @brief Shares a fixed byte limit across independent I/O or callback workers.
 */
class PayloadBudget final {
public:

    /**
     * @brief Start with an empty budget of the supplied capacity.
     * @param limit Maximum combined payload in bytes.
     */
    explicit constexpr PayloadBudget(std::size_t limit) noexcept : limit_(limit) {
    }

    /** @brief Snapshot of currently reserved bytes for diagnostics. */
    [[nodiscard]] std::size_t Used() const noexcept {
        return used_.load(std::memory_order_relaxed);
    }

    /**
     * @brief Reserve bytes before retaining new payload.
     * @param bytes Bytes about to be retained.
     * @return True when the budget accepted the full reservation.
     */
    [[nodiscard]] bool TryReserve(std::size_t bytes) noexcept {
        if (bytes == 0) {
            return true;
        }
        auto current = used_.load(std::memory_order_relaxed);
        while (bytes <= limit_ - current) {
            if (used_.compare_exchange_weak(current, current + bytes, std::memory_order_relaxed)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Return capacity after a payload is discarded or delivered.
     * @param bytes Previously reserved bytes to return.
     */
    void Release(std::size_t bytes) noexcept {
        if (bytes != 0) {
            used_.fetch_sub(bytes, std::memory_order_relaxed);
        }
    }

private:

    /**
     * @brief Fixed capacity shared by all reservations against this budget.
     */
    const std::size_t limit_;

    /**
     * @brief Charged bytes that remain owned by operations against this budget.
     */
    std::atomic<std::size_t> used_ = 0;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_PAYLOAD_BUDGET_H

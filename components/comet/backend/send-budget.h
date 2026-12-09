/**
 * @file send-budget.h
 * @brief Bounds native write and retransmission storage per worker.
 */

#ifndef XOS_COMET_BACKEND_SEND_BUDGET_H
#define XOS_COMET_BACKEND_SEND_BUDGET_H

#include <algorithm>
#include <cstddef>

namespace XOS::Comet::Detail {

/**
 * @brief Tracks bounded transport-owned bytes and preserves space for control traffic.
 */
class SendBudget final {
public:

    /**
     * @brief Set the combined send ceiling.
     * @param limit Maximum logical bytes retained by the transport.
     */
    explicit SendBudget(std::size_t limit) noexcept
        : limit_(limit),
          data_limit_(
              limit - std::min(limit / 2, std::clamp<std::size_t>(limit / 8, 2048, 1048576))) {
    }

    /**
     * @brief Check the space for a new send.
     * @param bytes Upper bound on additional retained bytes.
     * @param control Whether the frame may use the control reserve.
     * @return True if the send fits.
     */
    bool CanCharge(std::size_t bytes, bool control) const noexcept {
        const auto limit = control ? limit_ : data_limit_;
        return pending_ <= limit && bytes <= limit - pending_;
    }

    /**
     * @brief Account for newly retained bytes.
     * @param bytes Bytes allocated to the native or KCP write.
     */
    void Add(std::size_t bytes) noexcept {
        pending_ += bytes;
    }

    /**
     * @brief Release completed or discarded bytes.
     * @param bytes Previously charged bytes.
     */
    void Remove(std::size_t bytes) noexcept {
        pending_ -= bytes;
    }

private:

    /**
     * @brief Total and application-data ceilings and the current worker-owned charge.
     */
    const std::size_t limit_;
    const std::size_t data_limit_;
    std::size_t       pending_ = 0;
};

}  // namespace XOS::Comet::Detail

#endif

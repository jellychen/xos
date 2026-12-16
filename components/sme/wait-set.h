/**
 * @file wait-set.h
 * @brief Multiplex local views of interprocess queues and monotonic timers.
 */

#ifndef XOS_SME_WAIT_SET_H
#define XOS_SME_WAIT_SET_H

#include "port.h"

#include <optional>

namespace XOS::Sme {

/**
 * @brief Wait for any attached queue or timer in rotating registration order.
 * @details Use one thread per wait set. Attach retains a copy of the port handle.
 */
class WaitSet final {
public:

    /**
     * @brief Watch an endpoint for an unfiltered Receive.
     * @param port Endpoint sharing the monitored queue.
     * @return Stable zero-based attachment index until Clear.
     * @throws std::bad_alloc If registration fails.
     */
    [[nodiscard]] std::size_t Attach(const Port& port);

    /**
     * @brief Register a periodic timer without accumulating wakeup drift.
     * @param interval Positive period, clamped to a minimum of one nanosecond.
     * @return Stable timer index until Clear.
     * @throws std::bad_alloc If registration fails.
     */
    [[nodiscard]] std::size_t Every(Timeout interval);

    /**
     * @brief Check attached queues and timers fairly without consuming samples.
     * @param timeout Maximum wait budget.
     * @return Ready index or an empty-set, retry or timeout error.
     */
    [[nodiscard]] Result<std::size_t> Wait(Timeout timeout = {}) noexcept;

    /**
     * @brief Release all registered ports and timers.
     */
    void Clear() noexcept;

private:

    /**
     * @brief Store either a monitored port or a monotonic timer.
     */
    struct Entry {
        /**
         * @brief Retained port, absent for timers.
         */
        std::optional<Port> port_;

        /**
         * @brief Timer interval, zero for ports.
         */
        Timeout period_;

        /**
         * @brief Beginning of the current timer period.
         */
        std::chrono::steady_clock::time_point start_;
    };

    /**
     * @brief Registered ports and timers.
     */
    std::vector<Entry> entries_;

    /**
     * @brief Starting index for fair scanning.
     */
    std::size_t next_ = 0;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_WAIT_SET_H

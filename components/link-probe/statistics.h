/**
 * @file statistics.h
 * @brief Defines latency and loss measurements for a group of probes.
 */

#ifndef XOS_LINK_PROBE_STATISTICS_H
#define XOS_LINK_PROBE_STATISTICS_H

#include <chrono>
#include <cstddef>

namespace XOS::LinkProbe {

/**
 * @brief Summarizes the replies observed at a hop or direct destination.
 */
struct Statistics {
    /**
     * @brief Number of completed probes, including timeouts.
     */
    std::size_t sent_ = 0;
    /**
     * @brief Number of probes with a measured response.
     */
    std::size_t received_ = 0;
    /**
     * @brief Percentage of completed probes with no measured response, in [0, 100].
     */
    double loss_percent_ = 0;
    /**
     * @brief Minimum measured round trip, or zero without replies.
     */
    std::chrono::microseconds minimum_{};
    /**
     * @brief Mean measured round trip, or zero without replies.
     */
    std::chrono::duration<double, std::micro> mean_{};
    /**
     * @brief Maximum measured round trip, or zero without replies.
     */
    std::chrono::microseconds maximum_{};
};

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_STATISTICS_H

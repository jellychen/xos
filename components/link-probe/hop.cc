/**
 * @file hop.cc
 * @brief Computes statistics for the replies at one hop.
 */

#include "hop.h"

#include <algorithm>

namespace XOS::LinkProbe {

/**
 * @brief Aggregate matching replies and count probes that had no reply.
 * @return Measurements in microseconds and loss as a percentage.
 */
Statistics Hop::GetStatistics() const noexcept {
    // Accumulate latency in the same units as the public mean.
    Statistics              summary;
    decltype(summary.mean_) total{};
    summary.sent_ = samples_.size();

    for (const auto& sample : samples_) {
        if (!sample.rtt_) {
            continue;
        }
        if (summary.received_ == 0) {
            summary.minimum_ = summary.maximum_ = *sample.rtt_;
        }
        summary.minimum_ = std::min(summary.minimum_, *sample.rtt_);
        summary.maximum_ = std::max(summary.maximum_, *sample.rtt_);
        total += *sample.rtt_;
        ++summary.received_;
    }
    if (summary.sent_ != 0) {
        summary.loss_percent_ = 100.0 * static_cast<double>(summary.sent_ - summary.received_) /
                                static_cast<double>(summary.sent_);
    }
    if (summary.received_ != 0) {
        summary.mean_ = total / static_cast<double>(summary.received_);
    }
    return summary;
}

}  // namespace XOS::LinkProbe

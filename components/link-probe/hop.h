/**
 * @file hop.h
 * @brief Groups probes sent with a common hop limit.
 */

#ifndef XOS_LINK_PROBE_HOP_H
#define XOS_LINK_PROBE_HOP_H

#include "sample.h"
#include "statistics.h"

#include <vector>

namespace XOS::LinkProbe {

/**
 * @brief Owns the probes sent for one trace hop or direct destination.
 */
struct Hop {
    /**
     * @brief IPv4 TTL or IPv6 Hop Limit. Zero denotes the system default for direct probes.
     */
    int hop_limit_ = 0;
    /**
     * @brief Completed probes in transmission order.
     */
    std::vector<Sample> samples_;

    /**
     * @brief Compute response rates and latency from the current samples.
     * @return A summary with zero latency fields when there are no replies.
     */
    [[nodiscard]] Statistics GetStatistics() const noexcept;
};

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_HOP_H

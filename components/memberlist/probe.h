/**
 * @file probe.h
 * @brief Tracks one direct, indirect, relayed or application probe.
 */

#ifndef XOS_MEMBERLIST_PROBE_H
#define XOS_MEMBERLIST_PROBE_H

#include "completion.h"
#include "node.h"

#include <memory>
#include <optional>

namespace XOS::Memberlist::Detail {

/**
 * @brief Tracks one direct, indirect, relayed or application probe.
 */
struct Probe {
    /**
     * @brief Probed member and optional requester awaiting a relayed response.
     */
    Node    target_;
    Address requester_;

    /**
     * @brief Start, direct expiry, and final expiry of the probe.
     */
    Clock::time_point started_;
    Clock::time_point direct_until_;
    Clock::time_point deadline_;

    /**
     * @brief Completion for explicit application pings, absent on automatic probes.
     */
    std::shared_ptr<Completion> completion_;

    /**
     * @brief Request sequence for a relayed probe, and helper sources for automatic probes.
     */
    std::optional<std::uint32_t> relay_;
    std::vector<Address>         helpers_;
    std::vector<Address>         expected_nacks_;
    std::vector<Address>         nacks_;

    /**
     * @brief Whether to forward a NACK, and whether indirect/TCP probes have started.
     */
    bool nack_     = false;
    bool indirect_ = false;

    /**
     * @brief Stream used for reliable fallback, or zero when there is no stream.
     */
    StreamId stream_ = 0;
};

}

#endif

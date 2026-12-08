/**
 * @file browse-cache.h
 * @brief Bounded DNS-SD state for one discovery window.
 */

#ifndef XOS_LANHELLO_BROWSE_CACHE_H
#define XOS_LANHELLO_BROWSE_CACHE_H

#include "device.h"
#include "dns-record.h"

#include <chrono>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>

namespace XOS::LanHello::Detail {

/**
 * @brief Combines live records from multiple responses and retires expired or withdrawn records.
 */
class BrowseCache final {
public:

    using Clock = std::chrono::steady_clock;

    /**
     * @brief Store records received from a single responder.
     * @param packet Received DNS message.
     * @param scope Receiver-local IPv6 zone, or zero when unknown.
     * @param source Sender address in network byte order, valid for this call.
     * @param now Packet reception time on the monotonic clock.
     */
    void
    Accept(std::string_view packet, unsigned scope, std::string_view source, Clock::time_point now);

    /**
     * @brief Collect currently resolvable service endpoints, ordered by instance identifier.
     * @param now Snapshot time on the monotonic clock.
     * @param excludedId Local instance to omit, or empty to include all instances.
     * @return Devices with at least one live address.
     */
    [[nodiscard]] std::vector<Device> Devices(Clock::time_point now, std::string_view excludedId)
        const;

    /**
     * @brief Request missing SRV and address records without repeating the same query every poll.
     * @param now Follow-up time on the monotonic clock.
     * @param excludedId Local instance to ignore, or empty to resolve every instance.
     * @return A bounded batch of multicast query packets.
     */
    [[nodiscard]] std::vector<std::string> Questions(
        Clock::time_point now,
        std::string_view  excludedId);

private:

    using Origin  = std::pair<unsigned, std::string>;
    using Key     = std::tuple<DnsType, Origin, std::string, std::string, std::uint16_t>;
    using Times   = std::pair<Clock::time_point, Clock::time_point>;
    using Records = std::map<Key, Times>;

    /**
     * @brief Find the range for a type, sender and owner, including entries pending expiry.
     * @param type Resource record type.
     * @param origin Sender and local link scope.
     * @param owner Normalized owner name.
     * @return Iterators delimiting the record set.
     */
    [[nodiscard]] std::pair<Records::const_iterator, Records::const_iterator>
    Find(DnsType type, const Origin& origin, const std::string& owner) const;

    /**
     * @brief Find the most recently received live record for one owner.
     * @param type Resource record type.
     * @param origin Sender and local link scope.
     * @param owner Normalized owner name.
     * @param now Snapshot time.
     * @return Newest live record, or the map end when none are available.
     */
    [[nodiscard]] Records::const_iterator Newest(
        DnsType            type,
        const Origin&      origin,
        const std::string& owner,
        Clock::time_point  now) const;

    /**
     * @brief Records indexed by type, sender, owner, data and port, with received and expiry times.
     */
    Records records_;

    /**
     * @brief Next allowed follow-up time for each queried type and owner.
     */
    std::map<std::pair<DnsType, std::string>, Clock::time_point> queried_;
};

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_BROWSE_CACHE_H

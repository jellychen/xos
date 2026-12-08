/**
 * @file browse-cache.cc
 * @brief Collection and resolution of DNS-SD records during a bounded scan.
 */

#include "browse-cache.h"
#include "dns-wire.h"

#include <algorithm>
#include <iterator>

namespace XOS::LanHello::Detail {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Per-scan record capacity and per-pass follow-up limit.
 */
constexpr std::size_t kRecordLimit   = 4096;
constexpr std::size_t kQuestionLimit = 8;

}  // namespace

/**
 * @brief Select all records matching a type, sender and owner without allocating key strings.
 * @param records Cache being queried or updated.
 * @param type Record type.
 * @param origin Sender and scope.
 * @param owner Normalized owner.
 * @return Iterators for the matching key prefix.
 */
template <typename RecordMap>
auto BrowseCache::Find(
    RecordMap&       records,
    DnsType          type,
    const Origin&    origin,
    std::string_view owner) {
    const auto first = records.lower_bound(KeyView(type, origin, owner, {}, 0));
    auto       end   = first;
    while (end != records.end() && std::get<0>(end->first) == type &&
           std::get<1>(end->first) == origin && std::get<2>(end->first) == owner) {
        ++end;
    }
    return std::pair(first, end);
}

/**
 * @brief Apply record refreshes and withdrawals from one responder.
 * @param packet Complete response.
 * @param scope Local IPv6 zone.
 * @param source Source address bytes.
 * @param now Packet reception time.
 */
void BrowseCache::Accept(
    std::string_view  packet,
    unsigned          scope,
    std::string_view  source,
    Clock::time_point now) {
    AcceptRecords(ReadResponse(packet, scope), scope, source, now);
}

/**
 * @brief Apply refreshes and withdrawals without parsing the datagram again per request.
 * @param records Decoded resource records from the received datagram.
 * @param scope Local receiver zone.
 * @param source Sender address bytes.
 * @param now Packet reception time.
 */
void BrowseCache::AcceptRecords(
    std::span<const DnsRecord> records,
    unsigned                   scope,
    std::string_view           source,
    Clock::time_point          now) {
    if (records.empty()) {
        return;
    }
    const Origin origin(scope, source);
    bool         pruned = false;
    for (const auto& record : records) {
        const KeyView key(record.type_, origin, record.owner_, record.value_, record.port_);
        auto          position = records_.lower_bound(key);
        const bool    existing = position != records_.end() && position->first == key;
        if (record.ttl_ == 0) {
            // Allow a later announcement to restore a shared record before its goodbye expires.
            if (existing) {
                position->second.second = std::min(position->second.second, now + 1s);
            }
            continue;
        }
        if (record.flush_) {
            const auto [first, end] = Find(records_, record.type_, origin, record.owner_);
            for (auto current = first; current != end; ++current) {
                if ((!existing || current != position) && current->second.first <= now - 1s) {
                    current->second.second = std::min(current->second.second, now + 1s);
                }
            }
        }
        // Bound the conversion so very large DNS TTL values fit on every target's clock.
        const auto  ttl = std::chrono::seconds(std::min(record.ttl_, std::uint32_t{86400}));
        const Times times(now, now + ttl);
        if (existing) {
            position->second = times;
            continue;
        }
        if (records_.size() >= kRecordLimit) {
            // A full packet may have many new records. Sweep the bounded cache at most once.
            if (!pruned) {
                std::erase_if(
                    records_, [now](const auto& entry) { return entry.second.second <= now; });
                pruned   = true;
                position = records_.lower_bound(key);
            }
            if (records_.size() >= kRecordLimit) {
                continue;
            }
        }
        records_.emplace_hint(position, Key(key), times);
    }
}

/**
 * @brief Select the newest live value across records with the same type, sender and owner.
 * @param type Resource record type.
 * @param origin Sender and local link scope.
 * @param owner Normalized owner name.
 * @param now Snapshot time.
 * @return Latest unexpired resource record or the end iterator.
 */
BrowseCache::Records::const_iterator BrowseCache::Newest(
    DnsType           type,
    const Origin&     origin,
    std::string_view  owner,
    Clock::time_point now) const {
    auto [first, end] = Find(records_, type, origin, owner);
    auto latest       = records_.end();
    for (auto record = first; record != end; ++record) {
        if (record->second.second > now &&
            (latest == records_.end() || latest->second.first <= record->second.first)) {
            latest = record;
        }
    }
    return latest;
}

/**
 * @brief Build the final device list from live records on each responder's link.
 * @param now Snapshot time.
 * @param excludedId Device identifier to omit.
 * @return Deduplicated devices and numeric addresses.
 */
std::vector<Device> BrowseCache::Devices(Clock::time_point now, std::string_view excludedId) const {
    std::map<std::string, std::pair<Device, Clock::time_point>, std::less<>> peers;
    for (const auto& [key, times] : records_) {
        const auto& [type, origin, owner, instance, port] = key;
        if (type != DnsType::PTR || times.second <= now) {
            continue;
        }
        auto id = ReadInstanceId(instance);
        if (id == excludedId) {
            continue;
        }
        const auto service = Newest(DnsType::SRV, origin, instance, now);
        if (service == records_.end()) {
            continue;
        }
        const auto&              host        = std::get<3>(service->first);
        const auto               servicePort = std::get<4>(service->first);
        std::vector<std::string> addresses;
        for (const auto family : {DnsType::A, DnsType::AAAA}) {
            const auto [first, end] = Find(records_, family, origin, host);
            for (auto address = first; address != end; ++address) {
                if (address->second.second > now) {
                    addresses.push_back(std::get<3>(address->first));
                }
            }
        }
        if (addresses.empty()) {
            continue;
        }
        const auto metadata = Newest(DnsType::TXT, origin, instance, now);
        const auto name =
            metadata == records_.end() ? std::string_view{} : std::get<3>(metadata->first);
        auto position = peers.find(id);
        if (position == peers.end() || (position->second.first.port_ != servicePort &&
                                        position->second.second <= service->second.first)) {
            Device device{
                id, name.empty() ? id : std::string(name), servicePort, std::move(addresses)};
            peers.insert_or_assign(
                std::move(id), std::pair(std::move(device), service->second.first));
        } else if (position->second.first.port_ == servicePort) {
            auto& [device, seen] = position->second;
            device.addresses_.insert(
                device.addresses_.end(),
                std::make_move_iterator(addresses.begin()),
                std::make_move_iterator(addresses.end()));
            if (!name.empty() && (device.name_ == device.id_ || service->second.first >= seen)) {
                device.name_ = name;
            }
            seen = std::max(seen, service->second.first);
        }
    }
    std::vector<Device> devices;
    devices.reserve(peers.size());
    for (auto& [id, peer] : peers) {
        auto& addresses = peer.first.addresses_;
        std::sort(addresses.begin(), addresses.end());
        addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
        devices.push_back(std::move(peer.first));
    }
    return devices;
}

/**
 * @brief Schedule rate-limited follow-up queries for live unresolved PTR records.
 * @param now Current monotonic time.
 * @param excludedId Device identifier to omit.
 * @return Encoded questions to send in this pass.
 */
std::vector<std::string> BrowseCache::Questions(
    Clock::time_point now,
    std::string_view  excludedId) {
    std::vector<std::string> queries;
    std::erase_if(records_, [now](const auto& entry) { return entry.second.second <= now; });
    std::erase_if(queried_, [now](const auto& entry) { return entry.second <= now; });
    const auto ask = [&](DnsType type, const std::string& name) {
        if (queries.size() < kQuestionLimit &&
            queried_.try_emplace({type, name}, now + 1s).second) {
            queries.push_back(MakeQuery(name, type));
        }
    };
    for (const auto& [key, times] : records_) {
        const auto& [type, origin, owner, instance, port] = key;
        if (type != DnsType::PTR || times.second <= now || ReadInstanceId(instance) == excludedId) {
            continue;
        }
        if (queries.size() >= kQuestionLimit) {
            break;
        }
        // Follow the same live SRV record used by Devices during cache-flush grace periods.
        const auto service = Newest(DnsType::SRV, origin, instance, now);
        if (service == records_.end()) {
            ask(DnsType::SRV, instance);
            ask(DnsType::TXT, instance);
            continue;
        }
        const auto& host       = std::get<3>(service->first);
        const auto  hasAddress = [this, now, &host, &responseOrigin = origin](DnsType family) {
            const auto [first, end] = Find(records_, family, responseOrigin, host);
            return std::any_of(
                first, end, [now](const auto& entry) { return entry.second.second > now; });
        };
        if (!hasAddress(DnsType::A) && !hasAddress(DnsType::AAAA)) {
            ask(DnsType::A, host);
            ask(DnsType::AAAA, host);
        }
    }
    return queries;
}

}  // namespace XOS::LanHello::Detail

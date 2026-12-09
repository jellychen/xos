/**
 * @file retired.h
 * @brief Remembers recently closed UDP conversations across late retransmissions.
 */

#ifndef XOS_COMET_BACKEND_KCP_RETIRED_H
#define XOS_COMET_BACKEND_KCP_RETIRED_H

#include "peer.h"

#include <deque>
#include <unordered_map>

namespace XOS::Comet::Detail {

/**
 * @brief Bounded listener-local history of closed KCP generations.
 */
class RetiredConversations final {
public:

    /**
     * @brief Check whether an initial datagram belongs to a recently closed conversation.
     * @param key Source endpoint and conversation number.
     * @param now Current monotonic milliseconds.
     * @return True while a matching retirement is retained and live.
     */
    bool Contains(const DatagramKey& key, std::uint64_t now) const noexcept {
        const auto found = expiry_.find(key);
        return found != expiry_.end() && found->second > now;
    }

    /**
     * @brief Record a closed receiver while retaining only a bounded recent history.
     * @param key Source endpoint and conversation number.
     * @param now Current monotonic milliseconds.
     */
    void Remember(const DatagramKey& key, std::uint64_t now) noexcept {
        if (ordered_.size() == kLimit) {
            const auto& [oldKey, oldDeadline] = ordered_.front();
            const auto found                  = expiry_.find(oldKey);
            if (found != expiry_.end() && found->second == oldDeadline) {
                expiry_.erase(found);
            }
            ordered_.pop_front();
        }
        const auto deadline = now + kRetentionMs;
        try {
            ordered_.emplace_back(key, deadline);
            try {
                expiry_.insert_or_assign(key, deadline);
            } catch (const std::bad_alloc&) {
                ordered_.pop_back();
            }
        } catch (const std::bad_alloc&) {
            // Releasing a peer must succeed even when there is no memory for duplicate tracking.
        }
    }

private:

    /**
     * @brief Maximum history entries per listener and retention window in milliseconds.
     */
    static constexpr std::size_t   kLimit       = 16384;
    static constexpr std::uint64_t kRetentionMs = 30000;
    /**
     * @brief Bounded insertion order plus an O(1) expected lookup of the latest retirement.
     */
    std::deque<std::pair<DatagramKey, std::uint64_t>>            ordered_;
    std::unordered_map<DatagramKey, std::uint64_t, DatagramHash> expiry_;
};

}  // namespace XOS::Comet::Detail

#endif

/**
 * @file frame-pool.h
 * @brief Share packed verified frames across open aliases without a second path index.
 */

#ifndef STRATA_FS_FRAME_POOL_H
#define STRATA_FS_FRAME_POOL_H

#include "database/record.h"

#include <limits>

namespace XOS::Strata::Detail {

/**
 * @brief Append-only slabs addressed by non-repeating tickets under the volume lock.
 * @details The descriptor owns the revision and length. Revoking a grant invalidates
 * every old ticket without a scan of the descriptor table or a pointer into freed memory.
 */
class FramePool {
public:

    /**
     * @brief Append an independent, already verified frame if the grant permits it.
     * @param bytes Encoded payload, kept within a single slab.
     * @param available Remaining cache budget in bytes.
     * @param cached Total image charge, increased only when a new slab is needed.
     * @return A one-based ticket or zero if no storage is available.
     */
    std::uint64_t Add(ByteView bytes, Number available, Number& cached) {
        if (bytes.empty() || bytes.size() > kSize) {
            return 0;
        }
        if (slabs_.empty() || bytes.size() > kSize - slabs_.back().size()) {
            if (available < kCharge || next_ > std::numeric_limits<std::uint64_t>::max() - kSize) {
                return 0;
            }
            slabs_.emplace_back().reserve(kSize);
            cached += kCharge;
            next_ += kSize;
        }
        auto&      slab   = slabs_.back();
        const auto ticket = next_ - kSize + slab.size();
        slab.insert(slab.end(), bytes.begin(), bytes.end());
        return ticket;
    }

    /**
     * @brief Retrieve a complete immutable frame after checking the descriptor generation.
     * @param ticket Offset returned by Add.
     * @param length Exact stored length.
     * @return Empty on eviction, otherwise a borrowed span valid until eviction.
     */
    [[nodiscard]] ByteView Find(std::uint64_t ticket, std::size_t length) const noexcept {
        if (ticket < first_ || ticket >= next_) {
            return {};
        }
        const auto  offset = ticket - first_;
        const auto& slab   = slabs_[offset / kSize];
        const auto  pos    = offset % kSize;
        if (pos >= slab.size() || length > slab.size() - pos) {
            return {};
        }
        return ByteView(slab).subspan(pos, length);
    }

    /**
     * @brief Release every slab without ever reissuing any old ticket.
     * @return Returned bytes to deduct from the shared image charge.
     */
    Number Clear() noexcept {
        const auto charge = static_cast<Number>(slabs_.size()) * kCharge;
        std::vector<Bytes>{}.swap(slabs_);
        first_ = next_;
        return charge;
    }

private:

    /**
     * @brief Slab capacity and budget charge including directory growth and allocation overhead.
     */
    static constexpr std::size_t kSize   = 64 * 1024;
    static constexpr Number      kCharge = kSize + 128;

    /**
     * @brief Current ticket interval. Zero always denotes a cache miss.
     */
    std::uint64_t first_ = 1, next_ = 1;

    /**
     * @brief Frames never span two allocations. Each slab reserves its full charge once.
     */
    std::vector<Bytes> slabs_;
};

}

#endif

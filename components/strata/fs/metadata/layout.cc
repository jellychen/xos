/**
 * @file layout.cc
 * @brief Translate compact LOG extents using only the selected root.
 */

#include "layout.h"

#include "format.h"
#include "../container.h"

#include <algorithm>
#include <bit>

namespace XOS::Strata::Detail::Metadata {

static_assert(Layout::Boundary(Layout::limit_) == kIndexCapacity);

/**
 * @brief Reject malformed, reversed and out-of-range splits before serving any reads.
 * @param bytes Serialized content boundaries after checksum validation.
 * @param count Number of active extents in the candidate slot.
 * @return True only for a complete compact map.
 */
bool Layout::Decode(const unsigned char* bytes, unsigned count) noexcept {
    if (count < 2 || count > limit_) {
        return false;
    }
    Number previous = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto value = Get(bytes + 8 * i, 8);
        if (value > kCapacity || value % kSector || value < static_cast<std::uint64_t>(previous)) {
            return false;
        }
        previous  = static_cast<Number>(value);
        stops_[i] = previous;
    }
    count_ = count;
    return !stops_[0] && stops_[1] == unit_;
}

/**
 * @brief Write a portable little-endian array into a zeroed half sector.
 * @param bytes Destination with room for all initialized entries.
 */
void Layout::Encode(unsigned char* bytes) const noexcept {
    for (unsigned i = 0; i < count_; ++i) {
        Put(bytes + 8 * i, stops_[i], 8);
    }
}

/**
 * @brief Extend only the suffix. All published addresses remain unchanged.
 * @param end Validated exclusive metadata end, at most kIndexCapacity.
 * @param content Highest protected payload byte plus one.
 */
void Layout::Grow(Number end, Number content) noexcept {
    const auto stop = std::max(stops_[count_ - 1], (content + kSector - 1) & -Number(kSector));
    while (end > Boundary(count_)) {
        stops_[count_++] = stop;
    }
}

/**
 * @brief Resolve metadata arithmetically and use a fast path for sequential content growth.
 * @param metadata True for journal or tree bytes.
 * @param offset Logical byte position in the selected stream.
 * @param length Transfer length clipped to the next extent boundary.
 * @return Position relative to the end of the common header, or minus one on an invalid index.
 */
Number Layout::Locate(bool metadata, Number offset, Number& length) const noexcept {
    if (metadata) {
        const auto units = static_cast<unsigned>(offset / unit_);
        const auto shift = units < 16 ? 0U : std::bit_width(units) - 4U;
        const auto small = static_cast<unsigned>(offset / initial_);
        const auto index = small < 4   ? small
                           : units < 8 ? std::bit_width(small) + 1U
                                       : (units >> shift) + 8 * shift;
        if (index >= count_) {
            return -1;
        }
        length = std::min(length, Boundary(index + 1) - offset);
        return offset + stops_[index];
    }
    if (offset >= stops_[count_ - 1]) {
        return offset + Boundary(count_);
    }
    const auto end  = stops_.begin() + count_;
    const auto next = std::upper_bound(stops_.begin(), end, offset);
    length          = std::min(length, *next - offset);
    return offset + Boundary(static_cast<unsigned>(next - stops_.begin()));
}

/**
 * @brief Bound recovery by the physical EOF and the published metadata map.
 * @param bytes File length excluding the common header.
 * @return Logical metadata prefix physically reachable by the current root.
 */
Number Layout::Available(Number bytes) const noexcept {
    for (unsigned i = count_; i > 0; --i) {
        const auto extent = bytes - stops_[i - 1];
        if (extent > Boundary(i - 1)) {
            return std::min(extent, Boundary(i));
        }
    }
    return 0;
}

}

/**
 * @file page.cc
 * @brief Encode and validate leaf records and sparse branch separators.
 */

#include "page.h"

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Reset the header without clearing the unused gap on every append.
 * @param level Height above the leaves.
 */
void Page::Reset(unsigned level) noexcept {
    std::memset(bytes_.data(), 0, 12);
    bytes_[6] = static_cast<unsigned char>(level);
    Put(bytes_.data() + 8, 12, 2);
}

/**
 * @brief Pack one cell and its slot without splitting long binary keys.
 * @param key Ordered nonempty key.
 * @param value Corresponding payload.
 * @param removed True to write a deletion marker.
 * @return False before modifying a full page.
 */
bool Page::Append(View key, View value, bool removed) noexcept {
    auto*      data  = bytes_.data();
    const auto begin = Get(data + 8, 2);
    const auto count = Count() + 1;
    const auto end   = begin + 4 + key.size() + value.size();
    if (end > kPageSize - 2 * count) {
        return false;
    }
    Put(data + 4, count, 2);
    Put(data + 8, end, 2);
    Put(data + kPageSize - 2 * count, begin, 2);
    Put(data + begin, key.size(), 2);
    Put(data + begin + 2, removed ? kDeleted : value.size(), 2);
    std::memcpy(data + begin + 4, key.data(), key.size());
    if (!value.empty()) {
        std::memcpy(data + begin + 4 + key.size(), value.data(), value.size());
    }
    return true;
}

/**
 * @brief Zero padding and bind the checksum to the page address.
 * @param number Absolute page number.
 * @return Finalized checksum used by the parent.
 */
unsigned Page::Seal(unsigned number) noexcept {
    const auto end = Get(bytes_.data() + 8, 2);
    std::memset(bytes_.data() + end, 0, kPageSize - 2 * Count() - end);
    const auto crc = Checksum(number, bytes_.data() + 4, kPageSize - 4);
    Put(bytes_.data(), crc, 4);
    return crc;
}

/**
 * @brief Reject invalid offsets before returning a view into any serialized cell.
 * @param number Absolute location.
 * @param run Validated physical table interval.
 * @return True if every cell can be read safely.
 */
bool Page::Valid(unsigned number, const Run& run) const noexcept {
    const auto  count = Count();
    const auto* data  = bytes_.data();
    if (!count || count > (kPageSize - 12) / 7 || Level() > 24 ||
        (number < run.first_ + run.leaves_) != (Level() == 0) ||
        Get(data, 4) != Checksum(number, data + 4, kPageSize - 4)) {
        return false;
    }
    const auto limit = kPageSize - 2 * count;
    unsigned   start = 12;
    for (unsigned i = 0; i < count; ++i) {
        if (start + 4 > limit || Get(data + kPageSize - 2 * (i + 1), 2) != start) {
            return false;
        }
        const auto key  = static_cast<unsigned>(Get(data + start, 2));
        const auto tag  = static_cast<unsigned>(Get(data + start + 2, 2));
        const auto size = key + (tag == kDeleted ? 0U : tag);
        if (!key || size > STRATA_RECORD_MAX - (Level() ? 4 : 12) || start + 4 + size > limit ||
            (i && Key(i - 1) >= Key(i))) {
            return false;
        }
        if (Level()) {
            if (tag != 8) {
                return false;
            }
            const auto child = Get(data + start + 4 + key, 4);
            if (child < run.first_ || child >= number) {
                return false;
            }
        }
        start += 4 + size;
    }
    return start == Get(data + 8, 2);
}

/**
 * @brief Binary search leaf slots or first keys of child pages.
 * @param key Lower bound.
 * @param strict Exclude the exact key when requested.
 * @return First qualifying position or the slot count.
 */
unsigned Page::Bound(View key, bool strict) const noexcept {
    unsigned lo = 0, hi = Count();
    while (lo < hi) {
        const auto mid   = (lo + hi) / 2;
        const auto order = Key(mid).compare(key);
        if (order < 0 || (!order && strict)) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/**
 * @brief Materialize the selected slot for an iterator independent of cache pins.
 * @param cursor Leaf position and row destination.
 */
void Page::Copy(Cursor& cursor) const noexcept {
    auto&       target = cursor.row_;
    const auto* cell   = At(cursor.slot_);
    const auto  tag    = static_cast<unsigned>(Get(cell + 2, 2));
    cursor.removed_    = tag == kDeleted;
    target.start       = 0;
    target.key_size    = static_cast<unsigned>(Get(cell, 2));
    target.value_size  = cursor.removed_ ? 0 : tag;
    std::memcpy(target.data, cell + 4, target.key_size + target.value_size);
}

}

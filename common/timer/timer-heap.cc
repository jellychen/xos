/**
 * @file timer-heap.cc
 * @brief Maintains dense deadline keys and reverse positions in reusable slot pages.
 */

#include "timer-heap.h"

#include <algorithm>

namespace XOS::Common::Detail {

/**
 * @brief Start an empty heap backed by scheduler pages.
 * @param storage Slot storage that outlives the heap.
 */
TimerHeap::TimerHeap(const TimerStorage& storage) noexcept : storage_(storage) {
}

/**
 * @brief Read only the fields belonging to a heap position.
 * @param position Occupied position.
 * @return Key and index of the associated handle slot.
 */
TimerHeap::Node TimerHeap::Read(TimerIndex position) const noexcept {
    const auto& entry = storage_[position];
    return {entry.deadline_, entry.order_, entry.next_};
}

/**
 * @brief Publish a node and its reverse position without touching slot lifetime data.
 * @param position Destination position in the dense heap.
 * @param node Node to place.
 */
void TimerHeap::Place(TimerIndex position, const Node& node) noexcept {
    auto& entry                     = storage_[position];
    entry.deadline_                 = node.deadline_;
    entry.order_                    = node.order_;
    entry.next_                     = node.index_;
    storage_[node.index_].previous_ = position;
}

/**
 * @brief Insert the new key in its preallocated position.
 * @param index Detached timer slot.
 * @param deadline Absolute deadline in milliseconds.
 * @param order Insertion order for equal deadlines.
 */
void TimerHeap::Add(TimerIndex index, std::uint64_t deadline, std::uint64_t order) noexcept {
    SiftUp(size_++, {deadline, order, index});
}

/**
 * @brief Fill the removed position with the last node.
 * @param index Slot currently queued in the heap.
 */
void TimerHeap::Remove(TimerIndex index) noexcept {
    const auto position = storage_[index].previous_;
    if (position == --size_) {
        return;
    }

    /*
     * A replacement can violate heap order in only one direction.
     */
    const auto replacement = Read(size_);
    if (position > 0 && replacement < Read((position - 1) / arity_)) {
        SiftUp(position, replacement);
    } else {
        SiftDown(position, replacement);
    }
}

/**
 * @brief Return the first key without removing a registration.
 * @return Absolute millisecond deadline, or std::nullopt for an empty heap.
 */
std::optional<std::uint64_t> TimerHeap::NextDeadline() const noexcept {
    if (size_ == 0) {
        return std::nullopt;
    }
    return storage_[0].deadline_;
}

/**
 * @brief Extract the root when eligible for the current tick.
 * @param now Latest eligible millisecond deadline.
 * @param cutoff Last eligible queue insertion order.
 * @return Claimed slot, or kNoTimer when the root is absent or ineligible.
 */
TimerIndex TimerHeap::Take(std::uint64_t now, std::uint64_t cutoff) noexcept {
    if (size_ == 0) {
        return kNoTimer;
    }

    const auto root = Read(0);
    if (root.deadline_ > now || root.order_ > cutoff) {
        return kNoTimer;
    }

    if (--size_ != 0) {
        SiftDown(0, Read(size_));
    }
    return root.index_;
}

/**
 * @brief Move later parents down until the incoming node fits.
 * @param position Open position in the heap.
 * @param node Node to place.
 */
void TimerHeap::SiftUp(TimerIndex position, const Node& node) noexcept {
    while (position > 0) {
        const auto parent    = (position - 1) / arity_;
        const auto candidate = Read(parent);
        if (!(node < candidate)) {
            break;
        }
        Place(position, candidate);
        position = parent;
    }
    Place(position, node);
}

/**
 * @brief Promote the earliest child at each level until the incoming node fits.
 * @param position Open position in the heap.
 * @param node Node to place.
 */
void TimerHeap::SiftDown(TimerIndex position, const Node& node) noexcept {
    /*
     * Test for a leaf before multiplying so even the largest slot index cannot overflow.
     * The incoming node is independent of the positions overwritten on the way down.
     */
    while (size_ > 1 && position <= (size_ - 2) / arity_) {
        const auto first    = position * arity_ + 1;
        const auto count    = std::min(arity_, size_ - first);
        auto       best     = first;
        auto       earliest = Read(first);
        for (TimerIndex offset = 1; offset < count; ++offset) {
            const auto candidate = Read(first + offset);
            if (candidate < earliest) {
                best     = first + offset;
                earliest = candidate;
            }
        }
        if (!(earliest < node)) {
            break;
        }
        Place(position, earliest);
        position = best;
    }
    Place(position, node);
}

}  // namespace XOS::Common::Detail

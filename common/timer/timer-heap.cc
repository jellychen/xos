/**
 * @file timer-heap.cc
 * @brief Implements indexed minimum-deadline extraction and cancellation.
 */

#include "timer-heap.h"

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Compare a deadline and enqueue order with those of another entry.
 * @param deadline Candidate deadline in milliseconds.
 * @param order Candidate enqueue order.
 * @param other Entry to compare with.
 * @return True if the candidate comes first.
 */
bool Before(std::uint64_t deadline, std::uint64_t order, const TimerEntry& other) noexcept {
    if (deadline != other.deadline_) {
        return deadline < other.deadline_;
    }
    return order < other.order_;
}

}  // namespace

/**
 * @brief Start an empty heap backed by scheduler slots.
 * @param storage Slot storage that outlives the heap.
 */
TimerHeap::TimerHeap(const TimerStorage& storage) : storage_(storage) {
}

/**
 * @brief Grow reserved heap positions without moving the currently queued slots.
 * @param count Number of needed positions.
 * @throws std::bad_alloc If the segmented heap cannot grow.
 */
void TimerHeap::Reserve(std::size_t count) {
    if (count > entries_.size()) {
        entries_.resize(count);
    }
}

/**
 * @brief Fill a reserved position and restore order toward the root.
 * @param index Detached timer slot.
 */
void TimerHeap::Add(TimerIndex index) noexcept {
    SiftUp(size_++, index);
}

/**
 * @brief Fill the removed slot's position with the last entry.
 * @param index Slot currently queued in the heap.
 */
void TimerHeap::Remove(TimerIndex index) noexcept {
    const auto position    = storage_[index].previous_;
    const auto last        = --size_;
    const auto replacement = entries_[last];
    if (position == last) {
        return;
    }

    // The replacement can violate heap order in only one direction.
    const auto& entry = storage_[replacement];
    if (position > 0 &&
        Before(entry.deadline_, entry.order_, storage_[entries_[(position - 1) / 2]])) {
        SiftUp(position, replacement);
    } else {
        SiftDown(position, replacement);
    }
}

/**
 * @brief Return the root deadline without changing the heap.
 * @return Earliest absolute deadline in milliseconds, or std::nullopt when empty.
 */
std::optional<std::uint64_t> TimerHeap::NextDeadline() const noexcept {
    if (size_ == 0) {
        return std::nullopt;
    }
    return storage_[entries_.front()].deadline_;
}

/**
 * @brief Extract the root when its deadline has arrived.
 * @param now Latest eligible millisecond deadline.
 * @param cutoff Last eligible queue insertion order.
 * @return Due slot index, or kNoTimer when the root is ineligible.
 */
TimerIndex TimerHeap::Take(std::uint64_t now, std::uint64_t cutoff) noexcept {
    if (size_ == 0) {
        return kNoTimer;
    }

    const auto  index = entries_.front();
    const auto& entry = storage_[index];
    if (entry.deadline_ > now || entry.order_ > cutoff) {
        return kNoTimer;
    }
    Remove(index);
    return index;
}

/**
 * @brief Move later parents down to find a place for the incoming slot.
 * @param position Heap position available for placement.
 * @param index Timer slot to place.
 */
void TimerHeap::SiftUp(TimerIndex position, TimerIndex index) noexcept {
    auto&      entry    = storage_[index];
    const auto deadline = entry.deadline_;
    const auto order    = entry.order_;
    while (position > 0) {
        const auto parent      = (position - 1) / 2;
        const auto parentIndex = entries_[parent];
        auto&      parentEntry = storage_[parentIndex];
        if (!Before(deadline, order, parentEntry)) {
            break;
        }

        // Move only the parent. The incoming slot is written once, at its final position.
        entries_[position]    = parentIndex;
        parentEntry.previous_ = position;
        position              = parent;
    }

    entries_[position] = index;
    entry.previous_    = position;
}

/**
 * @brief Move the earliest children up to find a place for the incoming slot.
 * @param position Heap position available for placement.
 * @param index Timer slot to place.
 */
void TimerHeap::SiftDown(TimerIndex position, TimerIndex index) noexcept {
    auto&      entry    = storage_[index];
    const auto deadline = entry.deadline_;
    const auto order    = entry.order_;

    // The second half of the heap contains only leaves.
    while (position < size_ / 2) {
        auto       child      = position * 2 + 1;
        auto       childIndex = entries_[child];
        auto*      childEntry = &storage_[childIndex];
        const auto right      = child + 1;
        if (right < size_) {
            const auto rightIndex = entries_[right];
            auto&      rightEntry = storage_[rightIndex];
            if (Before(rightEntry.deadline_, rightEntry.order_, *childEntry)) {
                child      = right;
                childIndex = rightIndex;
                childEntry = &rightEntry;
            }
        }
        if (Before(deadline, order, *childEntry)) {
            break;
        }

        // Carry the incoming slot in locals to avoid repeatedly chasing its storage.
        entries_[position]    = childIndex;
        childEntry->previous_ = position;
        position              = child;
    }

    entries_[position] = index;
    entry.previous_    = position;
}

}  // namespace XOS::Common::Detail

/**
 * @file parallel-marker.h
 * @brief Concurrent discovery with a bounded private traversal stack.
 */

#ifndef COMPONENTS_MEMORA_PARALLEL_MARKER_H
#define COMPONENTS_MEMORA_PARALLEL_MARKER_H

#include "marker.h"
#include "platform.h"

#if !MEMORA_SINGLE_THREAD
#include <array>

namespace XOS::Memora::Detail {

/**
 * @brief Visits atomic fields without holding the shared queue lock.
 */
class ParallelMarker final {
public:

    /**
     * @brief Borrows the shared queue for one parallel trace.
     * @param queue Source of initial work and destination for overflow.
     * @param mutex Protects queue links and pending masks.
     */
    ParallelMarker(Marker& queue, Mutex& mutex) noexcept : queue_(queue), mutex_(mutex) {
    }

    /**
     * @brief Claims a target once across all workers and mutator assists.
     * @param cell Nullable target of a managed edge.
     */
    void Shade(Cell* cell) noexcept {
        if (!Marker::Discover(cell)) {
            return;
        }
        if (size_ == stack_.size()) [[unlikely]] {
            Donate();
        }
        stack_[size_++] = cell;
    }

    /**
     * @brief Processes independent blocks and all privately discovered descendants.
     * @param first Optional block reserved for this worker at phase start.
     * @return Total shared blocks claimed by this worker.
     */
    std::size_t Drain(MarkBlock first = {}) noexcept;

private:

    /**
     * @brief The collector owns these references through the completion barrier.
     */
    Marker& queue_;
    Mutex&  mutex_;

    /**
     * @brief Bound both auxiliary memory and the depth of a nonrecursive traversal.
     */
    std::array<Cell*, 512> stack_;
    std::size_t            size_ = 0;

    /**
     * @brief Moves half of a full stack to the shared page queue without allocating.
     */
    void Donate() noexcept;
};

}
#endif

#endif

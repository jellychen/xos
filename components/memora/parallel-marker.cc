/**
 * @file parallel-marker.cc
 * @brief Worker-private stacks and bounded work donation.
 */

#include "parallel-marker.h"

#if !MEMORA_SINGLE_THREAD
namespace XOS::Memora::Detail {

/**
 * @brief Publishes already claimed cells under the queue lock.
 */
void ParallelMarker::Donate() noexcept {
    /*
     * Work was marked before it entered the stack. Never rediscover it.
     */
    Guard lock(mutex_);
    while (size_ > stack_.size() / 2) {
        queue_.Schedule(stack_[--size_]);
    }
}

/**
 * @brief Retains ownership of each detached word until all its private descendants have drained.
 * @param first Optional first claim assigned before the helper starts.
 * @return Number of blocks removed from the shared queue.
 */
std::size_t ParallelMarker::Drain(MarkBlock first) noexcept {
    /*
     * A small claim batch amortizes locking while keeping work divisible.
     */
    std::size_t              claimed = 0;
    std::array<MarkBlock, 8> blocks;
    std::size_t              count = 0;
    if (first.page_) {
        blocks[count++] = first;
    }
    for (;;) {
        {
            Guard lock(mutex_);
            while (count < blocks.size() && queue_.HasWork()) {
                blocks[count++] = queue_.Claim();
            }
        }
        if (!count) {
            return claimed;
        }
        claimed += count;
        for (std::size_t i = 0; i < count; ++i) {
            /*
             * Only the mark bitmap and atomic edges can change outside the lock.
             */
            const auto& block = blocks[i];
            block.Scan(*this, block.page_->layout_->parallel_scan_);
            while (size_) {
                /*
                 * The cell prefix can have a nonzero offset inside its box.
                 */
                auto* cell = stack_[--size_];
                cell->span_->layout_->scan_cell_(*this, cell);
            }
        }
        count = 0;
    }
}

}
#endif

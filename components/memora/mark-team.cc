/**
 * @file mark-team.cc
 * @brief Parallel tracing, bounded work donation and helper synchronization.
 */

#include "mark-team.h"

#if !MEMORA_SINGLE_THREAD
#include <algorithm>

namespace XOS::Memora::Detail {

/**
 * @brief Caps the requested concurrency and avoids small parallel phases by default.
 * @param queue Shared page queue.
 * @param mutex Queue and phase lock.
 * @param workers Requested total parallelism or zero for automatic sizing.
 */
MarkTeam::MarkTeam(Marker& queue, Mutex& mutex, std::size_t workers) noexcept
    : queue_(queue),
      mutex_(mutex),
      limit_(
          std::clamp<std::size_t>(
              workers ? workers : std::thread::hardware_concurrency(),
              1,
              helpers_.size() + 1) -
          1),
      automatic_(!workers) {
}

/**
 * @brief Releases all started helpers after coordinator shutdown.
 */
MarkTeam::~MarkTeam() {
    if (!count_) {
        return;
    }
    {
        Guard lock(mutex_);
        shutdown_ = true;
    }
    wake_.notify_all();
    for (std::size_t i = 0; i < count_; ++i) {
        helpers_[i].join();
    }
}

/**
 * @brief Starts helpers once and synchronizes the end of this generation.
 * @return Blocks claimed off the coordinator thread.
 */
std::size_t MarkTeam::Trace() noexcept {
    /*
     * No mutator needs to wait on the trace lock while starting system threads.
     */
    while (count_ < limit_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            helpers_[count_] = std::thread(&MarkTeam::Run, this, count_);
            ++count_;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            /*
             * Continue with the successfully created subset after resource exhaustion.
             */
            limit_ = count_;
        }
#endif
    }
    if (!count_) {
        return 0;
    }
    {
        Guard lock(mutex_);
        queue_.SetParallel(true);
        for (std::size_t i = 0; i < count_; ++i) {
            initial_[i] = queue_.Claim();
        }
        remaining_ = count_;
        blocks_    = 0;
        ++epoch_;
    }
    wake_.notify_all();
    ParallelMarker(queue_, mutex_).Drain();

    /*
     * A temporarily empty queue is not termination while a private stack is live.
     */
    std::unique_lock lock(mutex_);
    complete_.wait(lock, [this] { return remaining_ == 0; });
    queue_.SetParallel(false);
    return blocks_;
}

/**
 * @brief Claims each epoch once, including when startup follows the first notification.
 * @param index Pool slot whose initial claim belongs to this worker.
 */
void MarkTeam::Run(std::size_t index) noexcept {
    /*
     * The coordinator waits for every started helper before advancing the epoch.
     */
    std::uint64_t    observed = 0;
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this, observed] { return shutdown_ || observed != epoch_; });
        if (shutdown_) {
            return;
        }
        observed = epoch_;
        lock.unlock();

        /*
         * The coordinator waits for completion before reusing any initial slot.
         */
        const auto blocks = ParallelMarker(queue_, mutex_).Drain(initial_[index]);
        lock.lock();
        blocks_ += blocks;
        if (--remaining_ == 0) {
            complete_.notify_one();
        }
    }
}

}
#endif

/**
 * @file broadcast-copy-probe.h
 * @brief Makes broadcast reservation observable while a callback copy is blocked.
 */

#ifndef XOS_BENCHMARK_COMET_BROADCAST_COPY_PROBE_H
#define XOS_BENCHMARK_COMET_BROADCAST_COPY_PROBE_H

#include "comet/server/push-result.h"

#include <atomic>
#include <future>

namespace XOS::Comet::Test {

/**
 * @brief A test callback whose first copy waits until the test releases it.
 */
class BroadcastCopyProbe final {
public:

    /**
     * @brief Attach the test synchronization counters.
     * @param entered Signal set when the first copy starts.
     * @param release Signal that lets the copy finish.
     * @param copies Number of callback copies.
     * @param calls Number of delivered completions.
     */
    BroadcastCopyProbe(
        std::promise<void>&             entered,
        const std::shared_future<void>& release,
        std::atomic<unsigned>&          copies,
        std::atomic<unsigned>&          calls) noexcept
        : entered_(entered), release_(release), copies_(copies), calls_(calls) {
    }

    /**
     * @brief Announce and pause the first copy outside the server's queue mutexes.
     * @param other Callback target to copy.
     */
    BroadcastCopyProbe(const BroadcastCopyProbe& other)
        : entered_(other.entered_),
          release_(other.release_),
          copies_(other.copies_),
          calls_(other.calls_) {
        if (copies_.fetch_add(1, std::memory_order_relaxed) == 0) {
            entered_.set_value();
            release_.wait();
        }
    }

    /**
     * @brief Move the callback into its initial std::function without pausing.
     * @param other Callback target to move.
     */
    BroadcastCopyProbe(BroadcastCopyProbe&& other) noexcept = default;

    /**
     * @brief Count any result delivered to this callback.
     * @param result Unused result.
     */
    void operator()(const PushResult&) const noexcept {
        calls_.fetch_add(1, std::memory_order_relaxed);
    }

private:

    /**
     * @brief Borrow synchronization state that outlives all callback copies.
     */
    std::promise<void>&             entered_;
    const std::shared_future<void>& release_;
    std::atomic<unsigned>&          copies_;
    std::atomic<unsigned>&          calls_;
};

}  // namespace XOS::Comet::Test

#endif

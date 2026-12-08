/**
 * @file barrier-closure.cc
 * @brief Implements a barrier using one atomic arrival counter.
 */

#include "barrier-closure.h"
#include "../diagnostics/check.h"

#include <atomic>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Shares a completion closure and an arrival counter between participants.
 */
class ClosureBarrier final {
public:

    /**
     * @brief Set the required arrivals and retain the completion closure.
     * @param count Positive number of arrivals.
     * @param done Closure moved into the barrier.
     */
    ClosureBarrier(std::size_t count, OnceCallback<void()> done) noexcept
        : remaining_(count), done_(std::move(done)) {
    }

    /**
     * @brief Record an arrival and let the last participant consume completion.
     * @throws Any exception emitted by the completion closure.
     */
    void operator()() {
        // The release/acquire chain publishes earlier participants' effects to the last one.
        const auto before = remaining_.fetch_sub(1, std::memory_order_acq_rel);
        CHECK(before != 0);
        if (before == 1) {
            std::move(done_).Run();
        }
    }

private:

    // Remaining arrivals and the closure accessed only by the final participant.

    /**
     * @brief Atomic count of arrivals still needed before invoking completion.
     */
    std::atomic<std::size_t> remaining_;

    /**
     * @brief One-shot closure invoked by the arrival that decrements the count to zero.
     */
    OnceCallback<void()> done_;
};

}  // namespace

/**
 * @brief Complete synchronously for an empty group or build a shared counter.
 * @param count Number of participants.
 * @param done Closure to execute at completion.
 * @return Callback shared by all participants.
 */
RepeatingCallback<void()> BarrierClosure(std::size_t count, OnceCallback<void()> done) {
    CHECK(done);
    if (count == 0) {
        std::move(done).Run();
        return RepeatingCallback<void()>([] { CHECK(false); });
    }
    return RepeatingCallback<void()>(std::in_place_type<ClosureBarrier>, count, std::move(done));
}

}  // namespace XOS::Common

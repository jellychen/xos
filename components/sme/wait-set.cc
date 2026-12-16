/**
 * @file wait-set.cc
 * @brief Poll ready ports and advance timer phases.
 */

#include "wait-set.h"

#include "platform/wait.h"

#include <algorithm>

namespace XOS::Sme {

/**
 * @brief Watch an endpoint for an unfiltered Receive.
 * @param port Endpoint sharing the monitored queue.
 * @return Stable zero-based attachment index until Clear.
 * @throws std::bad_alloc If registration fails.
 */
std::size_t WaitSet::Attach(const Port& port) {
    entries_.push_back({port, {}, {}});
    return entries_.size() - 1;
}

/**
 * @brief Register a periodic timer without accumulating wakeup drift.
 * @param interval Positive period, clamped to a minimum of one nanosecond.
 * @return Stable timer index until Clear.
 * @throws std::bad_alloc If registration fails.
 */
std::size_t WaitSet::Every(Timeout interval) {
    entries_.push_back(
        {std::nullopt, std::max(interval, Timeout(1)), std::chrono::steady_clock::now()});
    return entries_.size() - 1;
}

/**
 * @brief Check attached queues and timers fairly without consuming samples.
 * @param timeout Maximum wait budget.
 * @return Ready index or an empty-set, retry or timeout error.
 */
Result<std::size_t> WaitSet::Wait(Timeout timeout) noexcept {
    if (entries_.empty()) {
        return std::errc::invalid_argument;
    }
    using Clock      = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (;;) {
        const auto now = Clock::now();
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto index = next_;
            next_            = (next_ + 1) % entries_.size();
            auto& entry      = entries_[index];
            if (entry.port_) {
                if (entry.port_->IsReady()) {
                    return std::size_t(index);
                }
            } else if (now - entry.start_ >= entry.period_) {
                const auto ticks = (now - entry.start_) / entry.period_;
                entry.start_ += std::chrono::duration_cast<Clock::duration>(entry.period_ * ticks);
                return std::size_t(index);
            }
        }
        if (timeout.count() <= 0) {
            return std::errc::resource_unavailable_try_again;
        }
        if (now - start >= timeout) {
            return std::errc::timed_out;
        }
        Detail::Yield();
    }
}

/**
 * @brief Release all registered ports and timers.
 */
void WaitSet::Clear() noexcept {
    entries_.clear();
    next_ = 0;
}

}  // namespace XOS::Sme

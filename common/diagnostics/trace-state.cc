/**
 * @file trace-state.cc
 * @brief Validates trace labels and records events without growing the buffer.
 */

#include "trace-state.h"
#include "../strings/utf8.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Generator of distinct process-local trace lanes.
 */
constinit std::atomic<std::int64_t> kNextThread{1};

/**
 * @brief Retrieve the OS process identifier for trace export.
 * @return Positive process identifier.
 */
std::int64_t CurrentProcess() noexcept {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return getpid();
#endif
}

}  // namespace

/**
 * @brief Reserve the full event ring at construction.
 * @param capacity Positive maximum event count.
 * @throws std::bad_alloc If event storage cannot be allocated.
 */
TraceState::TraceState(std::size_t capacity) : process_(CurrentProcess()), ring_(capacity) {
}

/**
 * @brief Assign one stable lane per thread without a lookup table.
 * @return Process-local lane ID.
 */
std::int64_t TraceThread() noexcept {
    thread_local const auto id = kNextThread.fetch_add(1, std::memory_order_relaxed);
    return id;
}

/**
 * @brief Order endpoints deterministically when the trace clock reports a tie.
 * @return Next per-thread sequence.
 */
std::uint64_t NextTraceSequence() noexcept {
    thread_local std::uint64_t sequence = 0;
    return sequence++;
}

/**
 * @brief Copy valid bounded UTF-8 labels into a new event.
 * @param event Fresh event to initialize.
 * @param phase Event phase.
 * @param category Category to copy.
 * @param name Event name to copy.
 * @return True if initialization succeeded.
 */
bool TraceState::InitializeEvent(
    TraceEvent&       event,
    TraceEvent::Phase phase,
    std::string_view  category,
    std::string_view  name) const noexcept {
    if (name.empty() || name.size() > event.name_.size() ||
        category.size() > event.category_.size() || !IsValidUtf8(name) || !IsValidUtf8(category)) {
        return false;
    }
    std::copy(name.begin(), name.end(), event.name_.begin());
    std::copy(category.begin(), category.end(), event.category_.begin());
    event.name_bytes_     = static_cast<std::uint8_t>(name.size());
    event.category_bytes_ = static_cast<std::uint8_t>(category.size());
    event.timestamp_us_   = NowMicros();
    event.thread_         = TraceThread();
    event.sequence_       = NextTraceSequence();
    event.phase_          = phase;
    return true;
}

/**
 * @brief Record into an existing slot, counting completed events overwritten at capacity.
 * @param event Prepared record.
 */
void TraceState::Record(const TraceEvent& event) noexcept {
    const std::lock_guard lock(mutex_);
    ring_[next_] = event;
    next_        = (next_ + 1) % ring_.size();
    if (count_ < ring_.size()) {
        ++count_;
    } else if (overwritten_ < std::numeric_limits<std::int64_t>::max()) {
        ++overwritten_;
    }
}

/**
 * @brief Copy completed records while keeping snapshot allocation outside the recording lock.
 * @param overwritten Receives the count of overwritten records from the same snapshot.
 * @return Owned events in order of insertion into the ring.
 * @throws std::bad_alloc If snapshot allocation fails.
 */
std::vector<TraceEvent> TraceState::CopyEvents(std::int64_t& overwritten) const {
    std::vector<TraceEvent> snapshot;
    std::unique_lock        lock(mutex_);
    const auto              estimated = count_;
    lock.unlock();
    snapshot.reserve(estimated);
    lock.lock();
    if (snapshot.capacity() < count_) {
        // The ring grew while allocation was in flight. Reserving its immutable maximum
        // outside the lock avoids allocation during the copy even if more writers arrive.
        lock.unlock();
        snapshot.reserve(ring_.size());
        lock.lock();
    }

    overwritten      = overwritten_;
    const auto first = count_ == ring_.size() ? next_ : 0;
    for (std::size_t index = 0; index < count_; ++index) {
        snapshot.push_back(ring_[(first + index) % ring_.size()]);
    }
    return snapshot;
}

/**
 * @brief Sample the monotonic clock in microseconds since the origin.
 * @return Relative time, saturating at the clock's supported range.
 */
std::int64_t TraceState::NowMicros() const noexcept {
    const auto elapsed = Deadline(Deadline::Clock::now()).Remaining(origin_);
    return std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
}

}  // namespace XOS::Common::Detail

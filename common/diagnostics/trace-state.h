/**
 * @file trace-state.h
 * @brief Internal preallocated recording ring and trace clock.
 */

#ifndef COMMON_DIAGNOSTICS_TRACE_STATE_H
#define COMMON_DIAGNOSTICS_TRACE_STATE_H

#include "trace-event.h"
#include "../time/deadline.h"

#include <cstddef>
#include <mutex>
#include <string_view>
#include <vector>

namespace XOS::Common::Detail {

/**
 * @brief Fixed event storage shared during an in-flight write or snapshot.
 */
struct TraceState {
    /**
     * @brief Allocate an empty ring.
     * @param capacity Positive maximum retained event count.
     * @throws std::bad_alloc If event storage cannot be allocated.
     */
    explicit TraceState(std::size_t capacity);

    /**
     * @brief Initialize an inline event for the calling thread.
     * @param event Fresh event to initialize.
     * @param phase Event phase.
     * @param category UTF-8 category label.
     * @param name UTF-8 event name.
     * @return True if the labels were valid and the event was initialized.
     */
    [[nodiscard]] bool InitializeEvent(
        TraceEvent&       event,
        TraceEvent::Phase phase,
        std::string_view  category,
        std::string_view  name) const noexcept;

    /**
     * @brief Append a prepared event, overwriting the oldest entry when full.
     * @param event Prepared fixed-size record.
     */
    void Record(const TraceEvent& event) noexcept;

    /**
     * @brief Take a consistent copy of completed records in ring insertion order.
     * @param overwritten Receives the count of previously overwritten records.
     * @return Owned record snapshot.
     * @throws std::bad_alloc If snapshot storage cannot be allocated.
     */
    [[nodiscard]] std::vector<TraceEvent> CopyEvents(std::int64_t& overwritten) const;

    /**
     * @brief Read the trace clock at microsecond resolution.
     * @return Nonnegative time since construction.
     */
    [[nodiscard]] std::int64_t NowMicros() const noexcept;

    /**
     * @brief Fixed origin for all event timestamps in this recorder.
     */
    const Deadline::TimePoint origin_ = Deadline::Clock::now();

    /**
     * @brief OS process identifier included in exported events.
     */
    const std::int64_t process_;

    // The mutex protects the record contents and all ring cursors. Ring size never changes.

    /**
     * @brief Serializes ring access, snapshots, and updates to overwrite accounting.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Fixed-size backing storage for recorded events.
     */
    std::vector<TraceEvent> ring_;

    /**
     * @brief Slot used for the next append, wrapping at the end of the ring.
     */
    std::size_t next_ = 0;

    /**
     * @brief Number of records currently available to snapshot.
     */
    std::size_t count_ = 0;

    /**
     * @brief Cumulative number of records replaced after the ring filled.
     */
    std::int64_t overwritten_ = 0;
};

/**
 * @brief Obtain the current thread's stable trace lane identifier.
 * @return Positive process-local lane.
 */
[[nodiscard]] std::int64_t TraceThread() noexcept;

/**
 * @brief Issue a sequence number for a start, instant, counter or finish on this thread.
 * @return Next per-thread endpoint sequence.
 */
[[nodiscard]] std::uint64_t NextTraceSequence() noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_DIAGNOSTICS_TRACE_STATE_H

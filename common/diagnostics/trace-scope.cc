/**
 * @file trace-scope.cc
 * @brief Completes synchronous events exactly once from move-only RAII scopes.
 */

#include "trace-scope.h"
#include "trace-state.h"

#include <utility>

namespace XOS::Common {

/**
 * @brief Retain the event labels and their sampling context.
 * @param state Recorder state referenced weakly by the scope.
 * @param category UTF-8 category label.
 * @param name UTF-8 event name.
 */
TraceScope::TraceScope(
    const std::shared_ptr<Detail::TraceState>& state,
    std::string_view                           category,
    std::string_view                           name) noexcept {
    if (state->InitializeEvent(event_, Detail::TraceEvent::Phase::SLICE, category, name)) {
        state_ = state;
    }
}

/**
 * @brief Complete the slice if it is still active.
 */
TraceScope::~TraceScope() {
    Finish();
}

/**
 * @brief Move the pending scope and transfer completion responsibility.
 * @param other Scope to move from.
 */
TraceScope::TraceScope(TraceScope&& other) noexcept
    : state_(std::move(other.state_)), event_(other.event_) {
}

/**
 * @brief Observe whether a destination is still present.
 * @return True for a scope that has not been finished or detached.
 */
TraceScope::operator bool() const noexcept {
    return !state_.expired();
}

/**
 * @brief Finish once and record only on the thread that began the synchronous slice.
 * @return True when the completed slice was recorded.
 */
bool TraceScope::Finish() noexcept {
    auto state = std::exchange(state_, {}).lock();
    if (!state || Detail::TraceThread() != event_.thread_) {
        return false;
    }

    // Round the start and end to the same timebase to preserve the nesting of adjacent slices.
    event_.duration_us_  = state->NowMicros() - event_.timestamp_us_;
    event_.end_sequence_ = Detail::NextTraceSequence();
    state->Record(event_);
    return true;
}

}  // namespace XOS::Common

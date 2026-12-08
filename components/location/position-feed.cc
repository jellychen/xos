/**
 * @file position-feed.cc
 * @brief Buffers external fixes and wakes requests that can consume them.
 */

#include "position-feed.h"

#include "backend/backend.h"
#include "nmea.h"

#include <algorithm>

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
#include <condition_variable>
#endif
#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
#include <mutex>
#endif

namespace XOS::Location::Detail {

/**
 * @brief Stores the newest external fix and native waiter synchronization.
 */
struct FeedState {
#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    /**
     * @brief Guards fixes shared by native callers and browser pthreads.
     */
    std::mutex mutex_;
#endif
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    /**
     * @brief Wakes native readers on receipt of a fix.
     */
    std::condition_variable updated_;
#endif

    /**
     * @brief Most recent usable fix, which may be absent until the receiver has a signal.
     */
    std::optional<Position> latest_;
};

}  // namespace XOS::Location::Detail

namespace XOS::Location {
namespace {

/**
 * @brief Retain complementary measurements from NMEA sentences for the same fix.
 * @param position New position whose missing measurements may be filled.
 * @param previous Earlier report of the same location and time.
 */
void CompleteNmeaFix(Position& position, const Position& previous) {
    const auto keepIfMissing = [](auto& value, const auto& old) {
        if (!value) {
            value = old;
        }
    };
    keepIfMissing(position.altitude_meters_, previous.altitude_meters_);
    keepIfMissing(position.horizontal_accuracy_meters_, previous.horizontal_accuracy_meters_);
    keepIfMissing(position.vertical_accuracy_meters_, previous.vertical_accuracy_meters_);
    keepIfMissing(position.speed_meters_per_second_, previous.speed_meters_per_second_);
    keepIfMissing(position.course_degrees_, previous.course_degrees_);
}

/**
 * @brief Publish a valid fix to the cache and wake readers.
 * @param state Feed state, or null if the feed has been moved from.
 * @param position Fix supplied by the caller.
 * @param combine Whether to retain missing measurements from a matching NMEA fix.
 * @return True when the submitted position is valid, even if a newer fix is already stored.
 */
bool StoreFix(Detail::FeedState* state, const Position& position, bool combine) {
    if (!state || !IsValidPosition(position) || position.timestamp_ == Position{}.timestamp_ ||
        !Detail::IsPlausibleTimestamp(position.timestamp_)) {
        return false;
    }
#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
    const std::lock_guard lock(state->mutex_);
#endif
    // A wall clock correction can invalidate a fix that was valid when published.
    if (state->latest_ && position.timestamp_ < state->latest_->timestamp_ &&
        Detail::IsPlausibleTimestamp(state->latest_->timestamp_)) {
        return true;
    }
    Position updated = position;
    if (combine && state->latest_) {
        const auto& previous = *state->latest_;
        if (updated.timestamp_ == previous.timestamp_ && updated.latitude_ == previous.latitude_ &&
            updated.longitude_ == previous.longitude_ && updated.source_ == previous.source_) {
            CompleteNmeaFix(updated, previous);
        }
    }
    state->latest_ = updated;
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    state->updated_.notify_all();
#endif
    return true;
}

}  // namespace

/**
 * @brief Allocate shared fix storage.
 */
PositionFeed::PositionFeed() : state_(std::make_shared<Detail::FeedState>()) {
}

/**
 * @brief Store a valid fix without displacing newer data.
 * @param position External fix.
 * @return True when the fix was valid.
 */
bool PositionFeed::Publish(const Position& position) const {
    return StoreFix(state_.get(), position, false);
}

/**
 * @brief Publish the position encoded by an NMEA sentence.
 * @param sentence One complete sentence.
 * @return Published fix or the reason the sentence could not be used.
 */
PositionResult PositionFeed::PublishNmea(std::string_view sentence) const {
    auto result = ParseNmeaPosition(sentence);
    if (result && !StoreFix(state_.get(), result.GetValue(), true)) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    return result;
}

/**
 * @brief Create a source that waits for a sufficiently recent external fix.
 * @return Copyable provider retaining the feed state.
 */
PositionProvider PositionFeed::MakeProvider() const {
    return [state = state_](
               const RequestOptions& options,
               Detail::Deadline      deadline,
               const Cancellation&   stop) -> PositionResult {
        if (!state) {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }
        const auto earliest = Detail::EarliestFix(options, deadline);
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
        std::unique_lock lock(state->mutex_);
        // A short wait bounds cancellation latency even if the source stops publishing.
        while (!stop.IsCancelled() &&
               (!state->latest_ || !Detail::IsUsable(*state->latest_, earliest))) {
            const auto wait = std::min(Detail::Remaining(deadline), std::chrono::milliseconds(25));
            if (wait.count() == 0) {
                return PositionResult::Failure(Error::TIMED_OUT);
            }
            state->updated_.wait_for(lock, wait);
        }
#else
#if defined(__EMSCRIPTEN_PTHREADS__)
        const std::lock_guard lock(state->mutex_);
#endif
        if (!state->latest_ || !Detail::IsUsable(*state->latest_, earliest)) {
            return PositionResult::Failure(Error::WOULD_BLOCK);
        }
#endif
        if (stop.IsCancelled()) {
            return PositionResult::Failure(Error::CANCELLED);
        }
        return PositionResult::Success(*state->latest_);
    };
}

}  // namespace XOS::Location

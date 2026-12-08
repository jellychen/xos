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
#include <mutex>
#endif

namespace XOS::Location::Detail {

/**
 * @brief Stores the newest external fix and native waiter synchronization.
 */
struct FeedState {
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    /**
     * @brief Guards the fix and wakes native readers on publication.
     */
    std::mutex              mutex_;
    std::condition_variable updated_;
#endif

    /**
     * @brief Most recent usable fix, which may be absent until the receiver has a signal.
     */
    std::optional<Position> latest_;
};

}  // namespace XOS::Location::Detail

namespace XOS::Location {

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
    if (!state_ || !IsValidPosition(position) || position.timestamp_ == Position{}.timestamp_) {
        return false;
    }
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
    const std::lock_guard lock(state_->mutex_);
#endif
    if (!state_->latest_ || position.timestamp_ >= state_->latest_->timestamp_) {
        state_->latest_ = position;
#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)
        state_->updated_.notify_all();
#endif
    }
    return true;
}

/**
 * @brief Publish the position encoded by an NMEA sentence.
 * @param sentence One complete sentence.
 * @return Published fix or the reason the sentence could not be used.
 */
PositionResult PositionFeed::PublishNmea(std::string_view sentence) const {
    auto result = ParseNmeaPosition(sentence);
    if (result && !Publish(result.GetValue())) {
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
        const auto earliest = Detail::EarliestFix(options);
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
        static_cast<void>(deadline);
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

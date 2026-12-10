/**
 * @file composition-preview.cc
 * @brief Implements cancellable timeline scrubbing and random access to mixed samples.
 */

#include "composition-preview.h"
#include "timeline.h"
#include "timeline-time.h"

#include <algorithm>
#include <mutex>
#include <utility>

namespace XOS::AV {
namespace {

/**
 * @brief One asynchronous scrub request and its independently cancellable decode.
 */
struct FrameRequest {
    MediaTime          time_;  ///< Requested timeline time.
    Common::StopSource stop_;  ///< Stops superseded work at the next cancellation point.
    std::promise<Result<VideoFramePtr>>
          completion_;  ///< Fulfilled exactly once under the queue lock.
    Error cancellation_{
        Error::Code::CANCELLED,
        "Preview frame cancelled"};  ///< Reserved at submission.
};

/**
 * @brief Provide bounded interactive workers independent of export and source probing.
 * @return Component-owned preview task queue.
 */
Common::TaskRunner& PreviewTasks() {
    static Common::TaskRunner tasks(2, 32);
    return tasks;
}

}  // namespace

/**
 * @brief Serializes picture work and audio work separately for one prepared timeline.
 */
class CompositionPreview::State final : public std::enable_shared_from_this<State> {
public:

    /**
     * @brief Adopt a prepared timeline.
     * @param timeline Owned snapshot with clip indexes and decoder caches.
     */
    explicit State(std::unique_ptr<Detail::Timeline> timeline) : timeline_(std::move(timeline)) {
    }

    /**
     * @brief Return the immutable length without locking its decoders.
     * @return Exact timeline end.
     */
    MediaTime Duration() const noexcept {
        return timeline_->Duration();
    }

    /**
     * @brief Render a picture while holding exclusive access to the video state.
     * @param time Nonnegative timeline time.
     * @param stop Optional cancellation for this request.
     * @return Rendered picture, empty at EOF, or an error.
     */
    Result<VideoFramePtr> FrameAt(MediaTime time, Common::StopToken stop = {}) {
        return Detail::Run(Error::Code::DECODE, [&]() -> VideoFramePtr {
            if (time < MediaTime::zero()) {
                throw Error{Error::Code::INVALID_ARGUMENT, "Preview time must be nonnegative"};
            }
            if (time >= Duration()) {
                return {};
            }
            const std::lock_guard lock(video_mutex_);
            Detail::CheckStop(stop);
            return timeline_->RenderFrame(timeline_->FrameIndex(time), stop);
        });
    }

    /**
     * @brief Replace the unresolved preview request, queuing at most one worker for this preview.
     * @param time Requested timeline time.
     * @return Future for this request alone.
     */
    std::future<Result<VideoFramePtr>> Submit(MediaTime time) {
        auto request = std::make_shared<FrameRequest>(FrameRequest{.time_ = time});
        auto future  = request->completion_.get_future();
        if (time < MediaTime::zero()) {
            request->completion_.set_value(Result<VideoFramePtr>::Failure(
                {Error::Code::INVALID_ARGUMENT, "Preview time must be nonnegative"}));
            return future;
        }
        const std::lock_guard lock(queue_mutex_);
        CancelLocked();
        latest_ = request;
        if (scheduled_) {
            return future;
        }
        auto posted = Detail::Run(Error::Code::INTERNAL, [&] {
            if (!PreviewTasks().TryPost(
                    Common::TaskRunner::Task([self = shared_from_this()] { self->Drain(); }))) {
                throw Error{Error::Code::INTERNAL, "Preview queue is full"};
            }
        });
        if (posted) {
            scheduled_ = true;
        } else {
            latest_.reset();
            request->completion_.set_value(
                Result<VideoFramePtr>::Failure(std::move(posted).GetError()));
        }
        return future;
    }

    /**
     * @brief Resolve the outstanding request as cancelled without waiting on a running effect.
     */
    void Cancel() noexcept {
        const std::lock_guard lock(queue_mutex_);
        CancelLocked();
    }

    /**
     * @brief Access PCM without waiting for an independent picture decoder.
     * @param time Output time of the first audio sample.
     * @param stereo Writable interleaved stereo buffer.
     * @return Frames written or a typed error.
     */
    Result<std::size_t> ReadAudio(MediaTime time, std::span<float> stereo) {
        return Detail::Run(Error::Code::DECODE, [&] {
            if (time < MediaTime::zero() || stereo.size() % kAudioChannelCount != 0) {
                throw Error{
                    Error::Code::INVALID_ARGUMENT,
                    "Preview requires nonnegative time and complete stereo frames"};
            }
            const auto first     = Detail::Samples(time);
            const auto available = std::max<std::int64_t>(0, Detail::Samples(Duration()) - first);
            const auto frames    = static_cast<std::size_t>(
                std::min<std::uint64_t>(stereo.size() / kAudioChannelCount, available));
            if (frames > 0) {
                const std::lock_guard lock(audio_mutex_);
                timeline_->RenderAudio(first, stereo.first(frames * kAudioChannelCount));
            }
            return frames;
        });
    }

private:

    /**
     * @brief Interrupt and resolve the current request while the queue lock is held.
     */
    void CancelLocked() noexcept {
        if (auto request = std::exchange(latest_, {})) {
            request->stop_.request_stop();
            request->completion_.set_value(
                Result<VideoFramePtr>::Failure(std::move(request->cancellation_)));
        }
    }

    /**
     * @brief Render the latest request and discard results superseded while a frame was in flight.
     */
    void Drain() {
        for (;;) {
            std::shared_ptr<FrameRequest> request;
            {
                const std::lock_guard lock(queue_mutex_);
                if (!latest_) {
                    scheduled_ = false;
                    return;
                }
                request = latest_;
            }
            auto                  frame = FrameAt(request->time_, request->stop_.get_token());
            const std::lock_guard lock(queue_mutex_);
            if (latest_ == request) {
                latest_.reset();
                request->completion_.set_value(std::move(frame));
            }
        }
    }

    std::unique_ptr<Detail::Timeline>
        timeline_;  ///< Shared edit, with independent mixer and video caches.
    std::mutex
        video_mutex_;  ///< Serializes access to the video readers, renderer and video effect.
    std::mutex audio_mutex_;                ///< Serializes access to the mixer and audio effect.
    std::mutex queue_mutex_;                ///< Protects request ownership and worker scheduling.
    std::shared_ptr<FrameRequest> latest_;  ///< Only unresolved request, whether pending or active.
    bool scheduled_{};  ///< Whether a drain task already owns responsibility for this queue.
};

/**
 * @brief Adopt the compiled timeline.
 * @param timeline Owned edit with reader and blend state.
 */
CompositionPreview::CompositionPreview(std::unique_ptr<Detail::Timeline> timeline)
    : state_(std::make_shared<State>(std::move(timeline))) {
}

/**
 * @brief Cancel asynchronous requests before releasing the owner's snapshot reference.
 */
CompositionPreview::~CompositionPreview() {
    state_->Cancel();
}

/**
 * @brief Query the end of the edit.
 * @return Exact end time before output-frame rounding.
 */
MediaTime CompositionPreview::Duration() const noexcept {
    return state_->Duration();
}

/**
 * @brief Scrub the video output at a particular time.
 * @param time Time on the composition timeline.
 * @return Rendered frame, successful null at EOF, or a typed error.
 */
Result<VideoFramePtr> CompositionPreview::FrameAt(MediaTime time) {
    return state_->FrameAt(time);
}

/**
 * @brief Schedule a non-blocking scrub and supersede older asynchronous work.
 * @param time Time on the composition timeline.
 * @return Future for the requested output frame.
 */
std::future<Result<VideoFramePtr>> CompositionPreview::FrameAtAsync(MediaTime time) {
    return state_->Submit(time);
}

/**
 * @brief Cancel outstanding asynchronous picture requests.
 */
void CompositionPreview::CancelFrames() noexcept {
    state_->Cancel();
}

/**
 * @brief Read from any location on the shared mixer timeline.
 * @param time Output time of the first requested audio sample.
 * @param stereo Writable span of complete stereo samples.
 * @return Sample frames written or a typed error.
 */
Result<std::size_t> CompositionPreview::ReadAudio(MediaTime time, std::span<float> stereo) {
    return state_->ReadAudio(time, stereo);
}

}  // namespace XOS::AV

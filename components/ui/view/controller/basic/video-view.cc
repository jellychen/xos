/**
 * @file video-view.cc
 * @brief Coordinates native video playback and Skia presentation.
 */

#include "video-view.h"
#include "../../../system-support.h"
#include "../../../attr/attributes.h"
#include "../../../renderer/fit-rect.h"
#include "../../../renderer/video/video-presenter.h"
#include "common/thread/event-looper.h"
#include "common/thread/task-runner.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"

#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <future>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kVideoSourceClosedText[]        = "Video source closed";
constexpr char kHttpPrefix[]                   = "http://";
constexpr char kHttpsPrefix[]                  = "https://";
constexpr char kCover[]                        = "cover";
constexpr char kContain[]                      = "contain";
constexpr char kAutoAcceleration[]             = "auto";
constexpr char kSoftwareAcceleration[]         = "software";
constexpr char kRequiredAcceleration[]         = "required";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kPlaybackChangedEvent[] = "playback-changed";

/**
 * @brief Declarative property names.
 */
constexpr char kSrcAttribute[]                  = "src";
constexpr char kObjectFitAttribute[]            = "object-fit";
constexpr char kVolumeAttribute[]               = "volume";
constexpr char kAutoplayAttribute[]             = "autoplay";
constexpr char kLoopAttribute[]                 = "loop";
constexpr char kMutedAttribute[]                = "muted";
constexpr char kHardwareAccelerationAttribute[] = "hardware-acceleration";
constexpr char kPresentationAttribute[] = "presentation";

/**
 * @brief Supply a bounded set of control threads, with one thread assigned per source.
 * @return Queue on which a source retains control-thread affinity.
 */
Common::TaskRunner& PlaybackWorker() {
    static std::array<Common::TaskRunner, 4> workers{
        {{1, 64}, {1, 64}, {1, 64}, {1, 64}}
    };
    static std::atomic<unsigned> next{};
    return workers[next.fetch_add(1, std::memory_order_relaxed) % workers.size()];
}

/**
 * @brief Convert transport state into a UI status state.
 * @param state State reported by the AV engine.
 * @return Matching UI state.
 */
VideoPlaybackStatus::State ViewState(AV::VideoPlayer::State state) {
    using Status = VideoPlaybackStatus::State;
    switch (state) {
    case AV::VideoPlayer::State::PAUSED:    return Status::PAUSED;
    case AV::VideoPlayer::State::PLAYING:   return Status::PLAYING;
    case AV::VideoPlayer::State::BUFFERING: return Status::BUFFERING;
    case AV::VideoPlayer::State::SCRUBBING: return Status::SCRUBBING;
    case AV::VideoPlayer::State::ENDED:     return Status::ENDED;
    }
    return Status::FAILED;
}

/**
 * @brief Keep a playback session and its cancellation state alive across worker results.
 */
struct VideoSession {
    AV::MediaSource        source_;   ///< Source owned until its audio and video workers stop.
    AV::VideoPlayerOptions options_;  ///< Initial control and decoding settings.
    Common::TaskRunner&    worker_;   ///< Serial worker with the same thread for all calls.
    Common::StopSource     stop_;     ///< Source cancellation when detached or replaced.
    std::unique_ptr<Common::StopCallback<std::function<void()>>>
                                     relay_;   ///< Caller cancellation link.
    std::unique_ptr<AV::VideoPlayer> player_;  ///< Worker-owned decoder and audio transport.
};

}  // namespace

/**
 * @brief Manages one in-flight playback operation and applies its latest result to the view.
 */
class VideoView::Impl final {
public:

    explicit Impl(VideoView& view) : view_(view) {
    }

    using Result =
        AV::Result<std::pair<VideoPlaybackStatus, AV::VideoFramePtr>>;  ///< One tick outcome.

    /** @brief Latest position requested by an exact seek or a drag preview. */
    struct PositionRequest {
        AV::MediaTime time_;   ///< Source position requested by the user.
        bool          scrub_;  ///< Keep audio suspended for this position.
    };

    /**
     * @brief Prepare a new source without performing video or network I/O on the UI thread.
     * @param source Owned video source.
     * @param options Initial playback settings.
     */
    void Open(AV::MediaSource source, const AV::VideoPlayerOptions& options) {
        Reset();
        try {
            options_ = options;
            session_ = std::make_shared<VideoSession>(
                VideoSession{std::move(source), options, PlaybackWorker()});
            if (auto& callback = session_->options_.on_event_) {
                observer_ = std::make_shared<AV::VideoPlaybackCallback>(std::move(callback));
                callback  = [weak = std::weak_ptr(observer_)](const AV::VideoPlaybackEvent& event) {
                    if (auto observer = weak.lock()) {
                        (*observer)(event);
                    }
                };
            }
            auto stop        = session_->stop_;
            session_->relay_ = std::make_unique<Common::StopCallback<std::function<void()>>>(
                options.decode_.stop_, [stop]() mutable { stop.request_stop(); });
            session_->options_.decode_.stop_ = stop.get_token();
            status_.state_                   = VideoPlaybackStatus::State::LOADING;
            play_                            = autoplay_;
            dirty_                           = true;
        } catch (const std::exception& error) {
            Fail({AV::Error::Code::INTERNAL, error.what()});
        }
    }

    /**
     * @brief Cancel input work, then retire the transport on its control thread.
     */
    void Reset() noexcept {
        // Discard late worker notifications before cancelling a blocked open or seek.
        observer_.reset();
        if (auto old = std::exchange(session_, {})) {
            old->stop_.request_stop();
            try {
                // A queued or running task retains the session even if the view closes meanwhile.
                static_cast<void>(old->worker_.TryPost(
                    Common::TaskRunner::Task([old] { old->player_.reset(); })));
            } catch (const std::exception&) {
                // Cancellation remains in effect if the queue cannot accept a cleanup task.
            }
        }
        pending_ = {};
        active_preview_.reset();
        notify_failure_ = false;
        presenter_ = {};
        status_ = {};
        seek_.reset();
        play_.reset();
        begin_scrub_ = false;
        dirty_       = false;
    }

    /**
     * @brief Apply a typed failure to the UI state.
     * @param error Diagnostic retained for the owner.
     */
    void Fail(AV::Error error) {
        auto presenter = std::move(presenter_);
        auto status = std::move(status_);
        Reset();
        if (presenter.HasFrame()) {
            presenter_ = std::move(presenter);
            status_ = std::move(status);
        }
        status_.state_ = VideoPlaybackStatus::State::FAILED;
        status_.error_ = std::move(error);
    }

    /**
     * @brief Query whether frame preparation must keep being scheduled.
     * @return True while loading, transporting or processing pending controls.
     */
    bool NeedsTick() const noexcept {
        using State = VideoPlaybackStatus::State;
        return session_ && (pending_.valid() || play_.has_value() || seek_.has_value() || dirty_ ||
                            begin_scrub_ || presenter_.RefreshRequest() || status_.state_ == State::LOADING ||
                            status_.state_ == State::PLAYING || status_.state_ == State::BUFFERING);
    }

    /**
     * @brief Apply a finished worker result and post the next tick when needed.
     * @return True if the displayed image changed.
     */
    bool Poll() {
        bool changed = false;
        if (pending_.valid() &&
            pending_.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            active_preview_.reset();
            try {
                auto result = pending_.get();
                if (!result) {
                    auto error = std::move(result).GetError();
                    if (error.code_ == AV::Error::Code::AUDIO_DEVICE) {
                        // The engine keeps a paused decoder after device failure, allowing Play to
                        // retry.
                        status_.state_ = VideoPlaybackStatus::State::FAILED;
                        status_.error_ = std::move(error);
                        return false;
                    }
                    Fail(std::move(error));
                    return true;
                }
                auto [status, frame] = std::move(result).GetValue();
                if (!seek_ || seek_->scrub_) {
                    changed = presenter_.SetFrame(std::move(frame), pending_refresh_);
                    if (!changed) {
                        status.presentation_ = status_.presentation_;
                    }
                    status_ = std::move(status);
                }
            } catch (const std::exception& error) {
                Fail({AV::Error::Code::INTERNAL, error.what()});
                return true;
            }
        } else if (
            pending_.valid() && pending_remote_update_ &&
            status_.state_ == VideoPlaybackStatus::State::PLAYING &&
            Window::Clock::now() - pending_since_ >= std::chrono::milliseconds(140)) {
            status_.state_ = VideoPlaybackStatus::State::BUFFERING;
        }
        StartPending();
        return changed;
    }

    /** @brief Submit without waiting another native frame when no decoder job is active. */
    void StartPending() {
        if (NeedsTick() && !pending_.valid()) {
            Submit();
        }
    }

    /** @brief Interrupt a stale drag read when the final destination is far away. */
    void CancelPreviewBefore(AV::MediaTime time) noexcept {
        if (active_preview_) {
            const auto earlier = std::min(time, active_preview_->time_);
            const auto later   = std::max(time, active_preview_->time_);
            if (later - earlier > std::chrono::milliseconds(180)) {
                active_preview_->stop_.request_stop();
            }
        }
    }

    /**
     * @brief Submit at most one operation, coalescing seeks and controls between ticks.
     */
    void Submit() {
        try {
            if (status_.state_ == VideoPlaybackStatus::State::LOADING) {
                presenter_.SetPolicy(policy_);
            }
            auto acceleration = options_.decode_.acceleration_;
            if (!presenter_.AllowsCpu()) {
                if (status_.state_ == VideoPlaybackStatus::State::LOADING &&
                    acceleration == AV::Acceleration::SOFTWARE) {
                    Fail({AV::Error::Code::UNSUPPORTED, "GPU presentation requires hardware decoding"});
                    return;
                }
                acceleration = AV::Acceleration::REQUIRED;
            }
            auto preview =
                seek_ && seek_->scrub_ ? std::optional(ActivePreview{seek_->time_}) : std::nullopt;
            const auto stop = preview ? preview->stop_.get_token() : Common::StopToken{};
            // Existing observers can inspect packed pixels unless they opt into surface output.
            const auto output = options_.on_event_ && presenter_.AllowsCpu()
                                    ? options_.decode_.output_ : presenter_.Output();
            std::packaged_task<Result()> task([session = session_,
                                               seek    = seek_,
                                               stop,
                                               output,
                                               refresh = presenter_.RefreshRequest(),
                                               beginScrub   = begin_scrub_,
                                               play         = play_,
                                               dirty        = dirty_,
                                               muted        = muted_,
                                               volume       = options_.volume_,
                                               loop         = options_.loop_,
                                               acceleration] {
                return Tick(
                    *session,
                    output,
                    refresh,
                    seek,
                    stop,
                    beginScrub,
                    play,
                    dirty,
                    muted,
                    volume,
                    loop,
                    acceleration);
            });
            auto                         future = task.get_future();
            const auto reply  = seek_ || begin_scrub_ ? Common::EventLooper::CurrentTaskRunner()
                                                      : Common::SequencedTaskRunner{};
            const auto target = reply.RunsTasksInCurrentSequence() ? view_.weak_from_this()
                                                                   : std::weak_ptr<Element>{};
            if (!session_->worker_.TryPost(
                    Common::TaskRunner::Task([task = std::move(task), reply, target]() mutable {
                        task();
                        if (!target.expired()) {
                            try {
                                static_cast<void>(
                                    reply.TryPost(Common::SequencedTaskRunner::Task([target] {
                                        if (const auto view = target.lock()) {
                                            static_cast<VideoView&>(*view).PollPlayback();
                                        }
                                    })));
                            } catch (const std::bad_alloc&) {
                                // The regular frame clock also consumes the result.
                            }
                        }
                    }))) {
                // Keep the latest controls intact and retry at the next UI tick.
                return;
            }
            pending_refresh_       = static_cast<bool>(presenter_.RefreshRequest());
            pending_               = std::move(future);
            active_preview_        = std::move(preview);
            pending_remote_update_ = !seek_ && !begin_scrub_ &&
                                     std::holds_alternative<std::string>(session_->source_.Get());
            pending_since_ = Window::Clock::now();
            seek_.reset();
            begin_scrub_ = false;
            play_.reset();
            dirty_ = false;
        } catch (const std::exception& error) {
            Fail({AV::Error::Code::INTERNAL, error.what()});
        }
    }

    /**
     * @brief Drive a video on its control thread and capture the latest immutable picture.
     * @param session Owning worker session.
     * @param output Storage selected for the current draw device.
     * @param refresh Picture awaiting a new GPU export, superseded by newer decoder output.
     * @param seek Requested position, or no pending seek.
     * @param previewStop Cancellation for the current scrub preview.
     * @param beginScrub Whether to enter scrub mode before applying a position.
     * @param play Requested transport state, or no state change.
     * @param dirty Whether persistent controls changed.
     * @param muted Current mute setting.
     * @param volume Linear volume.
     * @param loop Whether to repeat playback.
     * @param acceleration Decoder policy captured before the worker starts opening the source.
     * @return Playback status and shared frame, or a typed error.
     */
    static Result Tick(
        VideoSession&                  session,
        AV::FrameOutput output,
        const AV::VideoFramePtr& refresh,
        std::optional<PositionRequest> seek,
        Common::StopToken              previewStop,
        bool                           beginScrub,
        std::optional<bool>            play,
        bool                           dirty,
        bool                           muted,
        float                          volume,
        bool                           loop,
        AV::Acceleration               acceleration) {
        if (session.stop_.stop_requested()) {
            return Result::Failure({AV::Error::Code::CANCELLED, kVideoSourceClosedText});
        }
        if (!session.player_) {
            session.options_.decode_.acceleration_ = acceleration;
            session.options_.decode_.output_ = output;
            auto opened = AV::VideoPlayer::OpenSource(session.source_, session.options_);
            if (!opened) {
                return Result::Failure(std::move(opened).GetError());
            }
            session.player_ = std::move(opened).GetValue();
        }
        auto& player = *session.player_;
        player.SetFrameOutput(output);
        if (dirty) {
            if (auto changed = player.SetVolume(volume); !changed) {
                return Result::Failure(std::move(changed).GetError());
            }
            player.SetMuted(muted);
            player.SetLooping(loop);
        }
        if (play == false) {
            if (auto paused = player.Pause(); !paused) {
                return Result::Failure(std::move(paused).GetError());
            }
        }
        if (beginScrub) {
            if (auto started = player.BeginScrub(); !started) {
                return Result::Failure(std::move(started).GetError());
            }
        }
        if (seek && seek->scrub_) {
            if (auto preview = player.ScrubTo(seek->time_, previewStop);
                !preview && !(previewStop.stop_requested() &&
                              preview.GetError().code_ == AV::Error::Code::CANCELLED)) {
                return Result::Failure(std::move(preview).GetError());
            }
        } else if (seek) {
            if (auto moved = player.EndScrub(seek->time_); !moved) {
                return Result::Failure(std::move(moved).GetError());
            }
        }
        if (play == true) {
            if (auto started = player.Play(); !started) {
                return Result::Failure(std::move(started).GetError());
            }
        }
        auto decoded = player.Update();
        const bool reexport = refresh && decoded && decoded.GetValue() == refresh &&
                              !previewStop.stop_requested();
        auto frame = reexport ? player.RefreshFrame() : std::move(decoded);
        if (!frame) {
            return Result::Failure(std::move(frame).GetError());
        }
        return Result::Success({
            {.state_           = ViewState(player.GetState()),
             .position_        = player.Position(),
             .duration_        = player.Info().duration_,
             .hardware_device_ = player.Info().hardware_device_},
            std::move(frame).GetValue()
        });
    }

    struct ActivePreview {
        AV::MediaTime      time_;
        Common::StopSource stop_;
    };

    std::optional<ActivePreview> active_preview_;     ///< In-flight drag that can be interrupted.
    Window::Clock::time_point    pending_since_;      ///< Current operation's queue time.
    bool                   pending_remote_update_{};  ///< Waiting on a network playback update.
    bool                   pending_refresh_{};  ///< Outstanding work included a texture re-export.
    VideoView&             view_;             ///< Owner used to wake the UI after a drag seek.
    AV::VideoPlayerOptions options_;          ///< Persistent playback configuration.
    VideoPlaybackStatus    status_;           ///< Last worker result on the UI thread.
    std::shared_ptr<VideoSession>  session_;  ///< Active source, retained by any outstanding job.
    std::shared_ptr<AV::VideoPlaybackCallback> observer_;  ///< Current source's worker listener.
    std::future<Result>            pending_;  ///< At most one in-flight decode or open operation.
    std::optional<PositionRequest> seek_;     ///< Newest pending seek for the worker.
    std::optional<bool>            play_;     ///< Whether transport should play or pause.
    bool                           begin_scrub_{};  ///< Enter scrub before processing a position.
    bool                           dirty_{};        ///< Controls changed since last submitted tick.
    bool                           autoplay_{};  ///< Whether a new source should start immediately.
    bool                           muted_{};     ///< Whether audio gain is suppressed.
    bool                           cover_{};     ///< Whether the frame is center-cropped.
    bool notify_failure_{};  ///< Deliver drawing failures outside the paint stack.
    VideoPresentationPolicy policy_{VideoPresentationPolicy::AUTO};  ///< Next source policy.
    Detail::VideoPresenter presenter_;  ///< Current picture and device-specific images.
};

/**

 * @brief Create a dormant viewport that wakes when a source is opened.

 */
VideoView::VideoView() : Element(true, false), impl_(std::make_unique<Impl>(*this)) {
}

/**

 * @brief Cancel the source and retire its controls.

 */
VideoView::~VideoView() {
    impl_->Reset();
}

/** @brief Preserve the configured decoder policy for generic and typed source opens. */
void VideoView::Open(AV::MediaSource source) {
    Open(std::move(source), impl_->options_);
}

/**
 * @brief Begin loading a video source.
 * @param source Media to retain.
 * @param options Initial playback options.
 */
void VideoView::Open(AV::MediaSource source, const AV::VideoPlayerOptions& options) {
    if (IsVideoViewSupported() == SystemSupport::UNSUPPORTED) {
        /*
         * Keep the AV notification sequence without starting the playback thread pool.
         * Observers may release the view during either notification.
         */
        const auto keepAlive = weak_from_this().lock();
        impl_->Reset();
        impl_->options_ = options;
        const auto observer = options;
        auto opened = AV::VideoPlayer::OpenSource(source, observer);
        if (!opened) {
            impl_->Fail(std::move(opened).GetError());
            Invalidate();
            Wake();
            if (HasEventSubscriber(kPlaybackChangedEvent)) {
                static_cast<void>(EmitEvent(kPlaybackChangedEvent, 0.0));
            }
            return;
        }
    }
    impl_->Open(std::move(source), options);
    Invalidate();
    Wake();
}

/**
 * @brief Begin opening a local file.
 * @param path Local video file.
 */
void VideoView::OpenFile(const std::filesystem::path& path) {
    Open(AV::MediaSource::File(path));
}

/**
 * @brief Begin opening an owned buffer.
 * @param bytes Encoded bytes transferred without copying.
 */
void VideoView::OpenMemory(std::vector<std::byte>&& bytes) {
    Open(AV::MediaSource::Memory(std::move(bytes)));
}

/**
 * @brief Begin opening one owned copy of borrowed bytes.
 * @param bytes Encoded video borrowed for the call.
 */
void VideoView::OpenMemory(std::span<const std::byte> bytes) {
    /*
     * An unsupported backend only reports the failure. Avoid copying the encoded asset.
     */
    if (IsVideoViewSupported() == SystemSupport::UNSUPPORTED) {
        Open(AV::MediaSource::Memory(AV::MediaSource::SharedBytes{}), impl_->options_);
        return;
    }
    Open(AV::MediaSource::Memory(bytes));
}

/**
 * @brief Begin opening a seekable HTTP(S) video.
 * @param url Absolute source URL.
 */
void VideoView::OpenUrl(std::string_view url) {
    Open(AV::MediaSource::Url(url));
}

/**

 * @brief Close the current source and repaint the empty viewport.

 */
void VideoView::Close() {
    impl_->Reset();
    SetFrameUpdatesEnabled(false);
    Invalidate();
}

/**

 * @brief Request playback on the worker.

 */
void VideoView::Play() {
    impl_->play_ = true;
    Wake();
}

/**

 * @brief Request a pause on the worker.

 */
void VideoView::Pause() {
    impl_->play_ = false;
    Wake();
}

/**

 * @brief Queue a pause and rewind together.

 */
void VideoView::Stop() {
    impl_->seek_ = Impl::PositionRequest{};
    Pause();
}

/**

 * @brief Queue a rewind and play together.

 */
void VideoView::Replay() {
    impl_->seek_ = Impl::PositionRequest{};
    Play();
}

/**
 * @brief Replace any pending scrub position.
 * @param time Source time relative to the start.
 * @return True if the position can be queued.
 */
bool VideoView::Seek(AV::MediaTime time) {
    if (!impl_->session_ || time < AV::MediaTime::zero()) {
        return false;
    }
    impl_->CancelPreviewBefore(time);
    impl_->seek_ = Impl::PositionRequest{time, false};
    impl_->StartPending();
    Wake();
    return true;
}

/** @brief Pause audio for drag previews. */
void VideoView::BeginScrub() {
    if (impl_->session_) {
        impl_->begin_scrub_ = true;
        impl_->StartPending();
        Wake();
    }
}

/** @brief Set the latest drag position and keep successful intermediate frames visible. */
bool VideoView::ScrubTo(AV::MediaTime time) {
    if (!impl_->session_ || time < AV::MediaTime::zero()) {
        return false;
    }
    impl_->seek_ = Impl::PositionRequest{time, true};
    impl_->StartPending();
    Wake();
    return true;
}

/** @brief Commit the latest position on pointer release. */
bool VideoView::EndScrub(AV::MediaTime time) {
    return Seek(time);
}

/**
 * @brief Store a new linear gain.
 * @param gain Finite amplitude in [0, 4].
 * @return True when accepted.
 */
bool VideoView::SetVolume(float gain) {
    if (!(gain >= 0 && gain <= 4)) {
        return false;
    }
    impl_->options_.volume_ = gain;
    impl_->dirty_           = true;
    Wake();
    return true;
}

/**
 * @brief Change mute without replacing the audio clock.
 * @param muted True for silence.
 */
void VideoView::SetMuted(bool muted) {
    impl_->muted_ = muted;
    impl_->dirty_ = true;
    Wake();
}

/**
 * @brief Set loop behavior on the existing and next source.
 * @param loop True to repeat.
 */
void VideoView::SetLooping(bool loop) {
    impl_->options_.loop_ = loop;
    impl_->dirty_         = true;
    Wake();
}

/**
 * @brief Set autoplay, including for a source that is still opening.
 * @param autoplay True to play as soon as preparation completes.
 */
void VideoView::SetAutoplay(bool autoplay) {
    impl_->autoplay_ = autoplay;
    if (Status().state_ == VideoPlaybackStatus::State::LOADING) {
        impl_->play_ = autoplay;
        Wake();
    }
}

/**
 * @brief Select the viewport fit policy.
 * @param cover True to center-crop.
 */
void VideoView::SetCover(bool cover) {
    impl_->cover_ = cover;
    Invalidate();
}

/**
 * @brief Inspect the last UI-side playback state.
 * @return Borrowed snapshot.
 */
const VideoPlaybackStatus& VideoView::Status() const noexcept {
    return impl_->status_;
}

/**
 * @brief Consume a completed frame and send the latest pending control.
 * @return True while the native host should keep polling.
 */
bool VideoView::PollPlayback() {
    const auto keepAlive      = weak_from_this().lock();
    const auto beforeState    = Status().state_;
    const auto beforePosition = Status().position_;
    if (impl_->Poll() || impl_->presenter_.RetryDraw()) {
        const auto bounds = GetBounds();
        MarkPaintDirty(SkRect::MakeWH(bounds.width(), bounds.height()));
        InvalidateAt(Window::Clock::now());
    }
    if ((std::exchange(impl_->notify_failure_, false) ||
         beforeState != Status().state_ || beforePosition != Status().position_) &&
        HasEventSubscriber(kPlaybackChangedEvent)) {
        static_cast<void>(EmitEvent(
            kPlaybackChangedEvent, std::chrono::duration<double>(Status().position_).count()));
    }
    const auto more = impl_->NeedsTick() || impl_->presenter_.RetryDraw();
    SetFrameUpdatesEnabled(more);
    return more;
}

/**

 * @brief Wake the host and submit an initial or control tick if no job is active.

 */
void VideoView::Wake() {
    const auto more = impl_->NeedsTick();
    SetFrameUpdatesEnabled(more);
    if (more) {
        InvalidateAt(Window::Clock::now());
    }
}

/**
 * @brief Update presentation from the native clock without blocking for background work.
 * @param time Current native frame time.
 * @return False because only a new picture should invalidate the raster cache.
 */
bool VideoView::OnFrame(Window::Clock::time_point time) {
    if (PollPlayback()) {
        InvalidateAt(time + std::chrono::milliseconds(8));
    }
    return false;
}

/**
 * @brief Draw the existing immutable frame and fill the remaining area with black.
 * @param canvas Current Skia canvas.
 * @param bounds Local viewport.
 */
void VideoView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    SkPaint background;
    background.setColor(SK_ColorBLACK);
    canvas.drawRect(bounds, background);
    auto result = impl_->presenter_.Image(
        canvas, impl_->status_, impl_->session_ &&
            (!impl_->options_.on_event_ || !impl_->presenter_.AllowsCpu()));
    if (impl_->presenter_.RetryDraw() || impl_->presenter_.RefreshRequest()) {
        SetFrameUpdatesEnabled(true);
        InvalidateAt(Window::Clock::now() + std::chrono::milliseconds(8));
    }
    if (!result) {
        impl_->presenter_.SetFrame({});
        impl_->Fail(std::move(result).GetError());
        impl_->notify_failure_ = true;
        SetFrameUpdatesEnabled(true);
        InvalidateAt(Window::Clock::now());
        return;
    }
    if (const auto& image = result.GetValue()) {
        canvas.save();
        canvas.clipRect(bounds);
        const auto destination =
            Detail::FitRect(SkSize::Make(image->width(), image->height()), bounds, impl_->cover_);
        canvas.drawImageRect(image, destination, SkSamplingOptions(SkFilterMode::kLinear));
        canvas.restore();
    }
}

/**
 * @brief Provide a stable default video viewport before a source opens.
 * @return Default 16:9 logical size.
 */
SkSize VideoView::MeasureContent() const noexcept {
    return SkSize::Make(320, 180);
}

/** @brief Select decoder acceleration without changing the window renderer. */
void VideoView::SetHardwareAcceleration(AV::Acceleration policy) noexcept {
    impl_->options_.decode_.acceleration_ = policy;
}

/** @brief Return the policy sampled by the next open. */
AV::Acceleration VideoView::HardwareAcceleration() const noexcept {
    return impl_->options_.decode_.acceleration_;
}

/** @brief Select the permitted decoder-to-window transfer routes for the next source. */
void VideoView::SetPresentationPolicy(VideoPresentationPolicy policy) noexcept {
    impl_->policy_ = policy;
}

/** @brief Inspect the configured presentation policy. */
VideoPresentationPolicy VideoView::PresentationPolicy() const noexcept {
    return impl_->policy_;
}

/**
 * @brief Accept media and playback XML attributes.
 * @param name Declarative attribute name.
 * @param value Borrowed attribute text.
 * @return True on a recognized and valid assignment.
 */
bool VideoView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kPresentationAttribute) {
        if (value == "auto") {
            SetPresentationPolicy(VideoPresentationPolicy::AUTO);
        } else if (value == "gpu") {
            SetPresentationPolicy(VideoPresentationPolicy::GPU);
        } else if (value == "direct") {
            SetPresentationPolicy(VideoPresentationPolicy::DIRECT);
        } else {
            return false;
        }
        return true;
    }
    if (name == kHardwareAccelerationAttribute) {
        AV::Acceleration acceleration;
        if (value == kAutoAcceleration) {
            acceleration = AV::Acceleration::AUTO;
        } else if (value == kSoftwareAcceleration) {
            acceleration = AV::Acceleration::SOFTWARE;
        } else if (value == kRequiredAcceleration) {
            acceleration = AV::Acceleration::REQUIRED;
        } else if (const auto enabled = Detail::ParseBoolean(value)) {
            acceleration = *enabled ? AV::Acceleration::AUTO : AV::Acceleration::SOFTWARE;
        } else {
            return false;
        }
        SetHardwareAcceleration(acceleration);
        return true;
    }
    if (name == kSrcAttribute) {
        if (value.empty()) {
            Close();
        } else if (value.starts_with(kHttpPrefix) || value.starts_with(kHttpsPrefix)) {
            OpenUrl(value);
        } else {
            OpenFile(std::filesystem::path(std::u8string(value.begin(), value.end())));
        }
        return true;
    }
    if (name == kObjectFitAttribute) {
        if (value != kCover && value != kContain) {
            return false;
        }
        SetCover(value == kCover);
        return true;
    }
    if (name == kVolumeAttribute) {
        float      gain{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), gain);
        return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() &&
               SetVolume(gain);
    }
    if (name == kAutoplayAttribute || name == kLoopAttribute || name == kMutedAttribute) {
        const auto flag = Detail::ParseBoolean(value);
        if (!flag) {
            return false;
        }
        if (name == kAutoplayAttribute) {
            SetAutoplay(*flag);
        } else if (name == kLoopAttribute) {
            SetLooping(*flag);
        } else {
            SetMuted(*flag);
        }
        return true;
    }
    return Element::SetAttribute(name, value);
}

}  // namespace XOS::UI

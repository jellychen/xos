/**
 * @file video-view.cc
 * @brief Coordinates native video playback and Skia presentation.
 */

#include "video-view.h"
#include "video-active-preview.h"

#include "video-position-request.h"

#include "video-network-wait.h"

#include "../../../assets/assets.h"
#include "../../../system-support.h"
#include "../../attr/attributes.h"
#include "../../base/element-host.h"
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
#include <cmath>
#include <future>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kVideoSourceClosedText[] = "Video source closed";
constexpr char kHttpPrefix[]            = "http://";
constexpr char kHttpsPrefix[]           = "https://";
constexpr char kCover[]                 = "cover";
constexpr char kContain[]               = "contain";
constexpr char kAutoAcceleration[]      = "auto";
constexpr char kSoftwareAcceleration[]  = "software";
constexpr char kRequiredAcceleration[]  = "required";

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
constexpr char kPresentationAttribute[]         = "presentation";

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
    /**
     * @brief Sum actual network waits in one tick, including many short range requests.
     */
    using NetworkWait = Detail::VideoNetworkWait;

    /**
     * @brief Present only for HTTP(S) input.
     */
    std::shared_ptr<NetworkWait> waiting_{};

    /**
     * @brief Source owned until its audio and video workers stop.
     */
    AV::MediaSource source_;

    /**
     * @brief Initial control and decoding settings.
     */
    AV::VideoPlayerOptions options_;

    /**
     * @brief Serial worker with the same thread for all calls.
     */
    Common::TaskRunner& worker_;

    /**
     * @brief Source cancellation when detached or replaced.
     */
    Common::StopSource stop_;

    /**
     * @brief Caller cancellation link.
     */
    std::unique_ptr<Common::StopCallback<std::function<void()>>> relay_;

    /**
     * @brief Worker-owned decoder and audio transport.
     */
    std::unique_ptr<AV::VideoPlayer> player_;

    /**
     * @brief Resume intent during a drag.
     */
    bool play_intent_{};

    /**
     * @brief Retain counts if automatic decoder negotiation retries.
     */
    std::uint64_t completed_loops_{};
};

}  // namespace

/**
 * @brief Manages one in-flight playback operation and applies its latest result to the view.
 */
class VideoView::Impl final {
public:

    /**
     * @brief Initialize the impl with the supplied view.
     * @param view View involved in this operation.
     */
    explicit Impl(VideoView& view) : view_(view) {
    }

    /**
     * @brief One tick outcome.
     */
    using Result = AV::Result<std::pair<VideoPlaybackStatus, AV::VideoFramePtr>>;

    /**
     * @brief Latest position requested by an exact seek or a drag preview.
     */
    using PositionRequest = Detail::VideoPositionRequest;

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
                VideoSession{{}, std::move(source), options, PlaybackWorker()});
            if (std::holds_alternative<std::string>(session_->source_.Get())) {
                auto& observe      = session_->options_.decode_.on_network_wait_;
                session_->waiting_ = std::make_shared<VideoSession::NetworkWait>();
                if (observe) {
                    wait_observer_ =
                        std::make_shared<std::function<void(bool)>>(std::move(observe));
                }
                observe = [waiting = session_->waiting_,
                           weak    = std::weak_ptr(wait_observer_)](bool active) {
                    waiting->Update(active);
                    if (const auto original = weak.lock()) {
                        (*original)(active);
                    }
                };
            }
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
            ApplySettings();
            play_  = autoplay_;
            dirty_ = true;
        } catch (const std::exception& error) {
            Fail({AV::Error::Code::INTERNAL, error.what()});
        }
    }

    /**
     * @brief Cancel input work, then retire the transport on its control thread.
     */
    void Reset() noexcept {
        ++revision_;
        pending_seek_.reset();
        commit_deadline_    = {};
        cancel_allowed_     = true;
        software_requested_ = allow_software_retry_ = false;
        last_path_                                  = VideoPlaybackStatus::Presentation::NONE;
        notify_presentation_                        = false;

        /*
         * Discard late worker notifications before cancelling a blocked open or seek.
         */
        observer_.reset();
        wait_observer_.reset();
        if (auto old = std::exchange(session_, {})) {
            old->stop_.request_stop();
            try {
                /*
                 * A queued or running task retains the session even if the view closes meanwhile.
                 */
                static_cast<void>(old->worker_.TryPost(
                    Common::TaskRunner::Task([old] { old->player_.reset(); })));
            } catch (const std::exception&) {
                /*
                 * Cancellation remains in effect if the queue cannot accept a cleanup task.
                 */
            }
        }
        pending_ = {};
        active_preview_.reset();
        notify_failure_ = false;
        presenter_      = {};
        status_         = {};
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
        auto status    = std::move(status_);
        Reset();
        status_ = std::move(status);
        if (presenter.HasFrame()) {
            presenter_ = std::move(presenter);
        } else {
            status_.presentation_ = VideoPlaybackStatus::Presentation::NONE;
            status_.frame_time_.reset();
        }
        status_.state_     = VideoPlaybackStatus::State::FAILED;
        status_.buffering_ = false;
        status_.requested_position_.reset();
        status_.error_ = std::move(error);
        ApplySettings();
    }

    /**
     * @brief Query whether frame preparation must keep being scheduled.
     * @return True while loading, transporting or processing pending controls.
     */
    bool NeedsTick() const noexcept {
        using State = VideoPlaybackStatus::State;
        return session_ && (pending_.valid() || software_requested_ || play_.has_value() ||
                            seek_.has_value() || dirty_ || begin_scrub_ ||
                            presenter_.RefreshRequest() || status_.state_ == State::LOADING ||
                            status_.state_ == State::PLAYING || status_.state_ == State::BUFFERING);
    }

    /**
     * @brief Apply a finished worker result and post the next tick when needed.
     * @param completed Completion handler for the request.
     * @return True if the displayed image changed.
     */
    bool Poll(std::optional<PositionRequest>& completed) {
        bool changed = false;
        if (pending_.valid() &&
            pending_.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            const bool cancelled = active_preview_ && active_preview_->stop_.stop_requested();
            active_preview_.reset();
            const auto submitted = std::exchange(pending_seek_, {});
            try {
                auto result = pending_.get();
                if (!result) {
                    auto error = std::move(result).GetError();
                    if (error.code_ == AV::Error::Code::AUDIO_DEVICE) {
                        /*
                         * The engine keeps a paused decoder after device failure, allowing Play to
                         * retry.
                         */
                        status_.state_     = VideoPlaybackStatus::State::FAILED;
                        status_.error_     = std::move(error);
                        status_.buffering_ = false;
                        status_.requested_position_.reset();
                        return false;
                    }
                    Fail(std::move(error));
                    return true;
                }
                auto [status, frame] = std::move(result).GetValue();
                if (!cancelled && (!seek_ || seek_->scrub_)) {
                    if (submitted) {
                        completed       = submitted;
                        cancel_allowed_ = true;
                    }
                    status.requested_position_ = seek_ ? std::optional(seek_->time_) : std::nullopt;
                    status.buffering_ = status.state_ == VideoPlaybackStatus::State::BUFFERING;
                    if (frame) {
                        status.frame_time_ = frame->timestamp_;
                    }
                    changed = !software_requested_ &&
                              presenter_.SetFrame(std::move(frame), pending_refresh_);
                    if (!changed) {
                        status.presentation_ = status_.presentation_;
                    }
                    status_ = std::move(status);
                    ApplySettings();
                }
            } catch (const std::exception& error) {
                Fail({AV::Error::Code::INTERNAL, error.what()});
                return true;
            }
        } else if (pending_.valid() && session_->waiting_) {
            if (seek_ && active_preview_ && active_preview_->deferred_) {
                CancelPreviewBefore(seek_->time_, seek_->scrub_);
            }
            const auto start = session_->waiting_->since_.load(std::memory_order_relaxed);
            if (start && Window::Clock::now().time_since_epoch() - Window::Clock::duration(start) >=
                             std::chrono::milliseconds(120)) {
                status_.buffering_ = true;
                if (status_.state_ == VideoPlaybackStatus::State::PLAYING) {
                    status_.state_ = VideoPlaybackStatus::State::BUFFERING;
                }
            }
        }
        if (completed && !completed->scrub_) {
            /*
             * A posted seek reply can run just before OnFrame. Hold the exact picture until
             * paint, with a short deadline for detached, hidden or occluded views.
             */
            commit_deadline_ = Window::Clock::now() + std::chrono::milliseconds(34);
        }
        if (commit_deadline_ == Window::Clock::time_point{} || seek_ || play_ || begin_scrub_ ||
            dirty_ || presenter_.RefreshRequest() || Window::Clock::now() >= commit_deadline_) {
            commit_deadline_ = {};
            StartPending();
        }
        return changed;
    }

    /**
     * @brief Submit without waiting another native frame when no decoder job is active.
     */
    void StartPending() {
        if (NeedsTick() && !pending_.valid()) {
            Submit();
        }
    }

    /**
     * @brief Interrupt a stale drag read when the final destination is far away.
     * @param time Time at which to evaluate the current state.
     * @param scrub Scrub.
     */
    void CancelPreviewBefore(AV::MediaTime time, bool scrub) noexcept {
        if (active_preview_ &&
            (!scrub || (cancel_allowed_ &&
                        Window::Clock::now() - pending_since_ >= std::chrono::milliseconds(12)))) {
            const auto earlier         = std::min(time, active_preview_->time_);
            const auto later           = std::max(time, active_preview_->time_);
            active_preview_->deferred_ = false;
            if (later - earlier > std::chrono::milliseconds(180)) {
                /*
                 * A fast range may already be completing a partially consumed packet. Allow it
                 * one tick to finish. Stalled requests remain immediately interruptible.
                 */
                if (session_->waiting_) {
                    const auto start = session_->waiting_->since_.load(std::memory_order_relaxed);
                    if (start &&
                        Window::Clock::now().time_since_epoch() - Window::Clock::duration(start) <
                            std::chrono::milliseconds(12)) {
                        active_preview_->deferred_ = true;
                        return;
                    }
                }

                /*
                 * Let the next preview finish even if the pointer keeps moving.
                 */
                cancel_allowed_ = false;
                active_preview_->stop_.request_stop();
            }
        }
    }

    /**
     * @brief Submit at most one operation, coalescing seeks and controls between ticks.
     */
    void Submit() {
        try {
            auto acceleration = options_.decode_.acceleration_;
            if (status_.state_ == VideoPlaybackStatus::State::LOADING) {
                /*
                 * Decide before the worker opens the decoder. Only the native host can
                 * request a CPU window. An occasional raster snapshot must not opt in.
                 */
                const auto  host   = view_.GetElementHost();
                const auto  window = host ? host->GetWindow() : nullptr;
                const bool  raster = window && window->GetRequestedRenderMode() == RenderMode::CPU;
                const auto& decode = options_.decode_;
                presenter_.SetPolicy(policy_, raster);
                allow_software_retry_ = policy_ == VideoPresentationPolicy::AUTO &&
                                        decode.acceleration_ == AV::Acceleration::AUTO &&
                                        decode.device_.empty() && !decode.device_context_;
                if (raster && allow_software_retry_) {
                    acceleration          = AV::Acceleration::SOFTWARE;
                    allow_software_retry_ = false;
                }
            }
            if (!presenter_.AllowsCpu()) {
                if (status_.state_ == VideoPlaybackStatus::State::LOADING &&
                    acceleration == AV::Acceleration::SOFTWARE) {
                    Fail(
                        {AV::Error::Code::UNSUPPORTED,
                         "GPU presentation requires hardware decoding"});
                    return;
                }
                acceleration = AV::Acceleration::REQUIRED;
            }
            auto preview =
                seek_ && seek_->scrub_ ? std::optional(ActivePreview{seek_->time_}) : std::nullopt;
            const auto stop   = preview ? preview->stop_.get_token() : Common::StopToken{};
            const auto output = presenter_.Output();
            std::packaged_task<Result()> task([session = session_,
                                               seek    = seek_,
                                               stop,
                                               output,
                                               refresh       = presenter_.RefreshRequest(),
                                               beginScrub    = begin_scrub_,
                                               play          = play_,
                                               dirty         = dirty_,
                                               muted         = muted_,
                                               volume        = options_.volume_,
                                               loop          = options_.loop_,
                                               retrySoftware = software_requested_,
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
                    retrySoftware,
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
                                /*
                                 * The regular frame clock also consumes the result.
                                 */
                            }
                        }
                    }))) {
                /*
                 * Keep the latest controls intact and retry at the next UI tick.
                 */
                return;
            }
            pending_refresh_    = static_cast<bool>(presenter_.RefreshRequest());
            pending_            = std::move(future);
            active_preview_     = std::move(preview);
            software_requested_ = false;
            pending_seek_       = seek_;
            pending_since_      = Window::Clock::now();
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
     * @param retrySoftware Reopen once when this GPU cannot import the automatic decoder.
     * @param acceleration Decoder policy captured before the worker starts opening the source.
     * @return Playback status and shared frame, or a typed error.
     */
    static Result Tick(
        VideoSession&                  session,
        AV::FrameOutput                output,
        const AV::VideoFramePtr&       refresh,
        std::optional<PositionRequest> seek,
        Common::StopToken              previewStop,
        bool                           beginScrub,
        std::optional<bool>            play,
        bool                           dirty,
        bool                           muted,
        float                          volume,
        bool                           loop,
        bool                           retrySoftware,
        AV::Acceleration               acceleration) {
        if (session.stop_.stop_requested()) {
            return Result::Failure({AV::Error::Code::CANCELLED, kVideoSourceClosedText});
        }
        if (session.waiting_) {
            session.waiting_->elapsed_ = {};
        }
        if (retrySoftware && session.player_) {
            /*
             * A GPU without a compatible importer can still use a real software decoder. Never
             * download a hardware picture to upload it again. Reopen only on the owning worker.
             */
            const auto state = session.player_->GetState();
            if (!seek) {
                seek = PositionRequest{
                    session.player_->Position(), state == AV::VideoPlayer::State::SCRUBBING};
            }
            if (!play) {
                play = state == AV::VideoPlayer::State::SCRUBBING
                           ? session.play_intent_
                           : state == AV::VideoPlayer::State::PLAYING ||
                                 state == AV::VideoPlayer::State::BUFFERING;
            }
            session.completed_loops_ += session.player_->LoopCount();
            session.player_.reset();
            dirty        = true;
            acceleration = AV::Acceleration::SOFTWARE;
        }
        if (play) {
            session.play_intent_ = *play;
        }
        if (!session.player_) {
            session.options_.decode_.acceleration_ = acceleration;
            session.options_.decode_.output_       = output;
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

        /*
         * A position command has already selected its exact picture. Sampling the clock here
         * would skip that picture on resume and can trigger another network request.
         */
        auto decoded =
            seek ? AV::Result<AV::VideoFramePtr>::Success(player.CurrentFrame()) : player.Update();
        const bool reexport =
            refresh && decoded && decoded.GetValue() == refresh && !previewStop.stop_requested();
        auto frame = reexport ? player.RefreshFrame() : std::move(decoded);
        if (!frame) {
            return Result::Failure(std::move(frame).GetError());
        }
        return Result::Success({
            {.state_           = ViewState(player.GetState()),
             .position_        = player.Position(),
             .duration_        = player.Info().duration_,
             .hardware_device_ = player.Info().hardware_device_,
             .loop_count_      = session.completed_loops_ + player.LoopCount()},
            std::move(frame).GetValue()
        });
    }

    /**
     * @brief Keep the current UI preference even while an older worker result is in flight.
     */
    void ApplySettings() noexcept {
        status_.volume_  = options_.volume_;
        status_.muted_   = muted_;
        status_.looping_ = options_.loop_;
    }

    using ActivePreview = Detail::VideoActivePreview;

    /**
     * @brief In-flight drag that can be interrupted.
     */
    std::optional<ActivePreview> active_preview_;

    /**
     * @brief Wait for the first paint after a seek.
     */
    Window::Clock::time_point commit_deadline_{};

    /**
     * @brief Current operation's queue time.
     */
    Window::Clock::time_point pending_since_;

    /**
     * @brief Position currently on the worker.
     */
    std::optional<PositionRequest> pending_seek_;

    /**
     * @brief Limit interruptions during continuous drags.
     */
    bool cancel_allowed_{true};

    /**
     * @brief Outstanding work included a texture re-export.
     */
    bool pending_refresh_{};

    /**
     * @brief Owner used to wake the UI after a drag seek.
     */
    VideoView& view_;

    /**
     * @brief Persistent playback configuration.
     */
    AV::VideoPlayerOptions options_;

    /**
     * @brief Last worker result on the UI thread.
     */
    VideoPlaybackStatus status_;

    /**
     * @brief Active source, retained by any outstanding job.
     */
    std::shared_ptr<VideoSession> session_;

    /**
     * @brief Source-scoped network observer.
     */
    std::shared_ptr<std::function<void(bool)>> wait_observer_;

    /**
     * @brief Current source's worker listener.
     */
    std::shared_ptr<AV::VideoPlaybackCallback> observer_;

    /**
     * @brief At most one in-flight decode or open operation.
     */
    std::future<Result> pending_;

    /**
     * @brief Newest pending seek for the worker.
     */
    std::optional<PositionRequest> seek_;

    /**
     * @brief Whether transport should play or pause.
     */
    std::optional<bool> play_;

    /**
     * @brief Enter scrub before processing a position.
     */
    bool begin_scrub_{};

    /**
     * @brief Controls changed since last submitted tick.
     */
    bool dirty_{};

    /**
     * @brief Whether a new source should start immediately.
     */
    bool autoplay_{};

    /**
     * @brief Whether audio gain is suppressed.
     */
    bool muted_{};

    /**
     * @brief Whether the frame is center-cropped.
     */
    bool cover_{};

    /**
     * @brief Persistent UI listener across source changes.
     */
    std::shared_ptr<EventCallback> on_event_;

    /**
     * @brief Invalidate outstanding events after reentrant controls.
     */
    std::uint64_t revision_{};

    /**
     * @brief Last successful device presentation.
     */
    VideoPlaybackStatus::Presentation last_path_{};

    /**
     * @brief Only for fully automatic decoder and presentation choices.
     */
    bool allow_software_retry_{};

    /**
     * @brief Reopen on the next serial worker operation.
     */
    bool software_requested_{};

    /**
     * @brief Report route changes outside of paint.
     */
    bool notify_presentation_{};

    /**
     * @brief Deliver drawing failures outside the paint stack.
     */
    bool notify_failure_{};

    /**
     * @brief Next source policy.
     */
    VideoPresentationPolicy policy_{VideoPresentationPolicy::AUTO};

    /**
     * @brief Current picture and device-specific images.
     */
    Detail::VideoPresenter presenter_;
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

/**
 * @brief Replace the UI observer without changing the decoder or its output format.
 * @param callback Handler for subsequent notifications.
 */
void VideoView::SetOnEvent(EventCallback callback) {
    impl_->on_event_ = callback ? std::make_shared<EventCallback>(std::move(callback)) : nullptr;
}

/**
 * @brief Notify the typed observer and named element listeners on the owning UI thread.
 * @param event Input or control event being dispatched.
 * @param changed Whether the previous state changed.
 * @return True if the operation succeeds.
 */
bool VideoView::Notify(Event event, bool changed) {
    static constexpr std::array names{
        "loading",
        "ready",
        "playing",
        "paused",
        "buffering",
        "buffered",
        "buffer-failed",
        "seeking",
        "seeked",
        "scrub-started",
        "scrubbed",
        "looped",
        "ended",
        "position",
        "frame",
        "presentation-changed",
        "settings-changed",
        "decoder-changed",
        "stopped",
        "replayed",
        "playback-error",
        "closed"};
    static_assert(names.size() == static_cast<std::size_t>(Event::CLOSED) + 1);
    const auto name      = names[static_cast<std::size_t>(event)];
    const bool named     = HasEventSubscriber(name);
    const bool transport = changed && HasEventSubscriber(kPlaybackChangedEvent);
    if (!impl_->on_event_ && !named && !transport) {
        return true;
    }
    const auto keepAlive = weak_from_this().lock();
    const auto revision  = impl_->revision_;
    const auto seconds   = std::chrono::duration<double>(Status().position_).count();
    if (const auto callback = impl_->on_event_) {
        try {
            const auto snapshot = Status();
            (*callback)(event, snapshot);
        } catch (...) {
            /*
             * A listener cannot convert a successful transport operation into a media error.
             */
        }
    }
    if (named && impl_->revision_ == revision) {
        static_cast<void>(EmitEvent(name, seconds));
    }
    if (transport && impl_->revision_ == revision) {
        static_cast<void>(EmitEvent(kPlaybackChangedEvent, seconds));
    }
    return impl_->revision_ == revision;
}

/**
 * @brief Preserve the configured decoder policy for generic and typed source opens.
 * @param source Source of the operation.
 */
void VideoView::Open(AV::MediaSource source) {
    Open(std::move(source), impl_->options_);
}

/**
 * @brief Begin loading a video source.
 * @param source Media to retain.
 * @param options Initial playback options.
 */
void VideoView::Open(AV::MediaSource source, const AV::VideoPlayerOptions& options) {
    const auto* file = std::get_if<std::filesystem::path>(&source.Get());
    const auto* url  = std::get_if<std::string>(&source.Get());
    if ((file && Assets::IsAsset(*file)) || (url && Assets::IsUrl(*url))) {
        const auto bytes = Assets::ReadFile(file ? *file : Assets::FromUtf8(*url));
        source = bytes ? AV::MediaSource::Memory(std::as_bytes(std::span(bytes.GetValue())))
                       : AV::MediaSource::Memory(AV::MediaSource::SharedBytes{});
    }
    if (IsVideoViewSupported() == SystemSupport::UNSUPPORTED) {
        /*
         * Keep the AV notification sequence without starting the playback thread pool.
         * Observers may release the view during either notification.
         */
        const auto keepAlive = weak_from_this().lock();
        impl_->Reset();
        impl_->options_       = options;
        const auto observer   = options;
        impl_->status_.state_ = VideoPlaybackStatus::State::LOADING;
        impl_->ApplySettings();
        if (!Notify(Event::LOADING, true)) {
            return;
        }
        const auto revision = impl_->revision_;
        auto       opened   = AV::VideoPlayer::OpenSource(source, observer);
        if (revision != impl_->revision_) {
            return;
        }
        if (!opened) {
            impl_->Fail(std::move(opened).GetError());
            Invalidate();
            Wake();
            Notify(Event::ERROR, true);
            return;
        }
    }
    impl_->Open(std::move(source), options);
    Invalidate();
    Wake();
    Notify(Status().error_ ? Event::ERROR : Event::LOADING, true);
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
 * @brief Retain shared encoded storage across asynchronous operations.
 * @param bytes Size in bytes.
 */
void VideoView::OpenMemory(const AV::MediaSource::SharedBytes& bytes) {
    Open(AV::MediaSource::Memory(bytes));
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
 * @brief Apply a per-request network deadline to this source.
 * @param url Resource URL supplied by the caller.
 * @param requestTimeout Request timeout.
 */
void VideoView::OpenUrl(std::string_view url, std::chrono::milliseconds requestTimeout) {
    Open(AV::MediaSource::Url(url, requestTimeout));
}

/**

 * @brief Close the current source and repaint the empty viewport.

 */
void VideoView::Close() {
    const bool wasOpen = Status().state_ != VideoPlaybackStatus::State::EMPTY;
    impl_->Reset();
    SetFrameUpdatesEnabled(false);
    Invalidate();
    if (wasOpen) {
        Notify(Event::CLOSED, true);
    }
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
    impl_->play_ = false;
    RequestPosition({}, Event::STOPPED);
}

/**

 * @brief Queue a rewind and play together.

 */
void VideoView::Replay() {
    impl_->play_ = true;
    RequestPosition({}, Event::REPLAYED);
}

/**
 * @brief Replace any pending scrub position.
 * @param time Source time relative to the start.
 * @return True if the position can be queued.
 */
bool VideoView::Seek(AV::MediaTime time) {
    return RequestPosition(time, Event::SEEKED);
}

/**
 * @brief Keep one in-flight command and the latest outstanding position.
 * @param time Time at which to evaluate the current state.
 * @param completion Completion.
 * @return True if the operation succeeds.
 */
bool VideoView::RequestPosition(AV::MediaTime time, Event completion) {
    const bool scrub = completion == Event::SCRUBBED;
    if (!impl_->session_ || time < AV::MediaTime::zero()) {
        return false;
    }
    ++impl_->revision_;
    impl_->commit_deadline_ = {};
    impl_->CancelPreviewBefore(time, scrub);
    if (!scrub) {
        impl_->begin_scrub_ = false;
    }
    impl_->status_.requested_position_ = time;
    impl_->seek_                       = Impl::PositionRequest{time, scrub, completion};
    impl_->StartPending();
    Wake();
    if (!impl_->session_) {
        Notify(Event::ERROR, true);
        return false;
    }
    Notify(Event::SEEKING);
    return true;
}

/**
 * @brief Pause audio for drag previews.
 */
void VideoView::BeginScrub() {
    if (impl_->session_) {
        impl_->begin_scrub_ = true;
        Wake();
    }
}

/**
 * @brief Set the latest drag position and keep successful intermediate frames visible.
 * @param time Time at which to evaluate the current state.
 * @return True if the operation succeeds.
 */
bool VideoView::ScrubTo(AV::MediaTime time) {
    return RequestPosition(time, Event::SCRUBBED);
}

/**
 * @brief Commit the latest position on pointer release.
 * @param time Time at which to evaluate the current state.
 * @return True if the operation succeeds.
 */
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
    if (impl_->options_.volume_ != gain) {
        impl_->options_.volume_ = gain;
        SettingsChanged();
    }
    return true;
}

/**
 * @brief Change mute without replacing the audio clock.
 * @param muted True for silence.
 */
void VideoView::SetMuted(bool muted) {
    if (impl_->muted_ != muted) {
        impl_->muted_ = muted;
        SettingsChanged();
    }
}

/**
 * @brief Set loop behavior on the existing and next source.
 * @param loop True to repeat.
 */
void VideoView::SetLooping(bool loop) {
    if (impl_->options_.loop_ != loop) {
        impl_->options_.loop_ = loop;
        SettingsChanged();
    }
}

/**
 * @brief A setting change is visible immediately even when the worker is busy.
 */
void VideoView::SettingsChanged() {
    impl_->ApplySettings();
    impl_->dirty_ = true;
    Wake();
    Notify(Event::SETTINGS_CHANGED);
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
    using State          = VideoPlaybackStatus::State;
    const auto keepAlive = weak_from_this().lock();
    const auto finish    = [&] {
        const bool more = impl_->NeedsTick() || impl_->presenter_.RetryDraw() ||
                          impl_->notify_presentation_ || impl_->notify_failure_;
        SetFrameUpdatesEnabled(more);
        return more;
    };
    if (std::exchange(impl_->notify_presentation_, false) &&
        !Notify(Event::PRESENTATION_CHANGED, true)) {
        return finish();
    }
    const bool                           drawFailure = std::exchange(impl_->notify_failure_, false);
    const auto                           beforeState = Status().state_;
    const auto                           beforePosition = Status().position_;
    const auto                           beforeLoops    = Status().loop_count_;
    const bool                           hardware       = !Status().hardware_device_.empty();
    const auto                           buffering      = Status().buffering_;
    std::optional<Impl::PositionRequest> completed;
    const bool                           changed = impl_->Poll(completed);
    if (changed || completed || impl_->presenter_.RetryDraw()) {
        const auto bounds = GetBounds();
        MarkPaintDirty(SkRect::MakeWH(bounds.width(), bounds.height()));
        InvalidateAt(Window::Clock::now());
    }

    const auto state          = Status().state_;
    const bool decoderChanged = hardware != !Status().hardware_device_.empty();
    const bool transition     = state != beforeState;
    if (drawFailure || (transition && state == State::FAILED)) {
        if (Status().error_ && Status().error_->code_ == AV::Error::Code::NETWORK &&
            !Notify(Event::BUFFER_FAILED)) {
            return finish();
        }
        Notify(Event::ERROR, true);
        return finish();
    }
    if (buffering != Status().buffering_ &&
        !Notify(Status().buffering_ ? Event::BUFFERING : Event::BUFFERED)) {
        return finish();
    }
    if (transition) {
        if (beforeState == State::LOADING && !Notify(Event::READY)) {
            return finish();
        }
        switch (state) {
        case State::PAUSED:
            if (!Notify(Event::PAUSED)) {
                return finish();
            }
            break;
        case State::PLAYING:
            if (!Notify(Event::PLAYING)) {
                return finish();
            }
            break;
        case State::SCRUBBING:
            if (!Notify(Event::SCRUB_STARTED)) {
                return finish();
            }
            break;
        case State::ENDED:
            if (!Notify(Event::ENDED)) {
                return finish();
            }
            break;
        default: break;
        }
    }
    if (beforeState != State::LOADING && decoderChanged && !Notify(Event::DECODER_CHANGED)) {
        return finish();
    }
    if (Status().loop_count_ != beforeLoops && !Notify(Event::LOOPED)) {
        return finish();
    }
    if (completed && !Notify(completed->scrub_ ? Event::SCRUBBED : Event::SEEKED)) {
        return finish();
    }
    if (completed &&
        (completed->completion_ == Event::STOPPED || completed->completion_ == Event::REPLAYED) &&
        !Notify(completed->completion_)) {
        return finish();
    }
    if (changed && Status().frame_time_ && !Notify(Event::FRAME)) {
        return finish();
    }
    if (beforePosition != Status().position_ && !Notify(Event::POSITION)) {
        return finish();
    }
    if ((transition || decoderChanged || beforePosition != Status().position_ ||
         buffering != Status().buffering_) &&
        HasEventSubscriber(kPlaybackChangedEvent)) {
        static_cast<void>(EmitEvent(
            kPlaybackChangedEvent, std::chrono::duration<double>(Status().position_).count()));
    }
    return finish();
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
    auto result =
        impl_->presenter_.Image(canvas, impl_->status_, static_cast<bool>(impl_->session_));
    if (impl_->presenter_.RetryDraw() || impl_->presenter_.RefreshRequest()) {
        SetFrameUpdatesEnabled(true);
        InvalidateAt(Window::Clock::now() + std::chrono::milliseconds(8));
    }
    if (!result) {
        impl_->presenter_.SetFrame({});
        if (impl_->session_ && impl_->allow_software_retry_ && !Status().hardware_device_.empty() &&
            result.GetError().code_ == AV::Error::Code::UNSUPPORTED) {
            impl_->allow_software_retry_ = false;
            impl_->software_requested_   = true;
            impl_->commit_deadline_      = {};
            Wake();
            return;
        }
        impl_->Fail(std::move(result).GetError());
        impl_->notify_failure_ = true;
        SetFrameUpdatesEnabled(true);
        InvalidateAt(Window::Clock::now());
        return;
    }
    if (const auto& image = result.GetValue()) {
        const auto path = Status().presentation_;
        if (path != VideoPlaybackStatus::Presentation::NONE) {
            impl_->commit_deadline_ = {};
        }
        if (path != VideoPlaybackStatus::Presentation::NONE && impl_->last_path_ != path) {
            impl_->last_path_           = path;
            impl_->notify_presentation_ = true;
            SetFrameUpdatesEnabled(true);
            InvalidateAt(Window::Clock::now());
        }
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

/**
 * @brief Select decoder acceleration without changing the window renderer.
 * @param policy Policy for hardware acceleration.
 */
void VideoView::SetHardwareAcceleration(AV::Acceleration policy) noexcept {
    impl_->options_.decode_.acceleration_ = policy;
}

/**
 * @brief Return the policy sampled by the next open.
 * @return Active video acceleration setting.
 */
AV::Acceleration VideoView::HardwareAcceleration() const noexcept {
    return impl_->options_.decode_.acceleration_;
}

/**
 * @brief Select the permitted decoder-to-window transfer routes for the next source.
 * @param policy Policy for presentation policy.
 */
void VideoView::SetPresentationPolicy(VideoPresentationPolicy policy) noexcept {
    impl_->policy_ = policy;
}

/**
 * @brief Inspect the configured presentation policy.
 * @return Active frame presentation policy.
 */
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
        } else if (value == "compatible") {
            SetPresentationPolicy(VideoPresentationPolicy::COMPATIBLE);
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
        const auto gain = Detail::ParseNumber(value);
        return gain && SetVolume(*gain);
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

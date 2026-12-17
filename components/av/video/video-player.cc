/**
 * @file video-player.cc
 * @brief Schedules preview frames from an audio or monotonic playback clock.
 */

#include "video-player.h"
#include "operation.h"
#include "playback-notify.h"
#include "../audio/audio-context.h"
#include "../audio/audio-reader.h"
#include "../audio/system-support.h"
#include <net/protocol/http/downloader.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::AV {
namespace {

using EventType = VideoPlaybackEvent::Type;
using Detail::Notify;

/**
 * @brief Validate volume against the shared audio mixer's range.
 * @param gain Linear amplitude.
 */
void CheckVolume(float gain) {
    if (!std::isfinite(gain) || gain < 0 || gain > 4) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Video volume must be between 0 and 4"};
    }
}

}  // namespace

/**
 * @brief Coordinates local decoding, mixer voice ownership, and transport time.
 */
class VideoPlayer::Impl final {
public:

    using Clock = std::chrono::steady_clock;  ///< Clock used when audio is inactive.

    /**
     * @brief Open and prepare the source while leaving the device closed.
     * @param source Owned file, memory or HTTP(S) input.
     * @param options Initial playback settings.
     */
    Impl(const MediaSource& source, const VideoPlayerOptions& options)
        : source_(source), options_(options) {
        CheckVolume(options_.volume_);
        if (const auto* path = std::get_if<std::filesystem::path>(&source_.Get());
            path && !path->empty()) {
            source_ = MediaSource::File(std::filesystem::absolute(*path));
        }
        if (std::holds_alternative<std::string>(source_.Get())) {
            auto& wait = options_.decode_.on_network_wait_;
            wait       = [this, observer = std::move(wait)](bool active) {
                if (active && options_.on_event_) {
                    BeginBuffering();
                }
                if (observer) {
                    observer(active);
                }
            };
        }
        auto opened = VideoReader::OpenSource(source_, options_.decode_);
        if (!opened) {
            throw std::move(opened).GetError();
        }
        reader_ = std::move(opened).GetValue();
        Present(MediaTime{});
        if (!image_ && reader_->AtEnd()) {
            throw Error{Error::Code::DECODE, "The video contains no decodable frames"};
        }
    }

    /**
     * @brief Query whether the session is running or buffering.
     * @return True if transport updates should keep advancing.
     */
    bool IsRunning() const noexcept {
        return state_ == State::PLAYING || state_ == State::BUFFERING;
    }

    /**
     * @brief Start or resume the session at the current position.
     */
    void Play() {
        if (scrub_resume_) {
            scrub_resume_ = true;
            return;
        }
        if (IsRunning()) {
            return;
        }
        if (state_ == State::ENDED) {
            Seek(MediaTime{});
        }
        StartSound();
        wall_  = Clock::now();
        state_ = audio_running_ ? State::BUFFERING : State::PLAYING;
    }

    /**
     * @brief Freeze the session, optionally sampling its clock first.
     * @param update Whether to sample the current position.
     */
    void Pause(bool update) {
        if (scrub_resume_) {
            scrub_resume_ = false;
            return;
        }
        if (IsRunning() && update) {
            Update(false);
        }
        if (audio_running_) {
            audio_->Pause(voice_);
            audio_running_ = false;
        }
        if (state_ != State::ENDED) {
            state_ = State::PAUSED;
        }
    }

    /**
     * @brief Set a new timestamp and align the audio on resume.
     * @param time Desired nonnegative position.
     */
    void Seek(MediaTime time) {
        if (time < MediaTime::zero()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "Video time must be nonnegative"};
        }
        const auto resume = scrub_resume_.value_or(IsRunning());
        scrub_resume_.reset();
        Pause(false);
        state_ = State::PAUSED;
        Present(ClampTime(time));
        RepositionSound();
        if (resume) {
            Play();
        }
    }

    /** @brief Pause audio once and remember the play intent for the end of the drag. */
    void BeginScrub() {
        if (!scrub_resume_) {
            const auto resume = IsRunning();
            Pause(false);
            scrub_resume_ = resume;
        }
    }

    /** @brief Move the preview without seeking or restarting the audio voice. */
    VideoFramePtr ScrubTo(MediaTime time, Common::StopToken stop) {
        if (time < MediaTime::zero()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "Video time must be nonnegative"};
        }
        Detail::CheckStop(stop);
        BeginScrub();
        const auto target  = ClampTime(time);
        auto       preview = reader_->ScrubFrameAt(target, stop);
        if (!preview) {
            throw std::move(preview).GetError();
        }
        image_    = std::move(preview).GetValue();
        position_ = target;
        return image_;
    }

    /** @brief Pause and advance one presentation frame with no timebase approximation. */
    bool StepForward() {
        if (scrub_resume_) {
            Pause(false);
            Seek(position_);
        }
        Pause(false);
        auto next = reader_->Read();
        if (!next) {
            throw std::move(next).GetError();
        }
        if (auto frame = std::move(next).GetValue()) {
            position_ = std::max(MediaTime::zero(), frame->timestamp_);
            image_    = std::move(frame);
            state_    = State::PAUSED;
            RepositionSound();
            return true;
        }
        return false;
    }

    /** @brief Observe a complete operation once, including its typed error if any. */
    template <class Work>
    auto Control(Error::Code fallback, Work&& work, EventType type = EventType::UPDATED) {
        if (!options_.on_event_) {
            return Detail::Run(fallback, std::forward<Work>(work));
        }
        const auto  state    = GetState();
        const auto  position = position_;
        const auto* frame    = image_.get();
        const auto  loops    = loops_;
        auto        result   = Detail::Run(fallback, std::forward<Work>(work));
        if (!result) {
            buffering_ = false;
            if (result.GetError().code_ == Error::Code::NETWORK) {
                Emit(EventType::BUFFER_FAILED, &result.GetError());
            }
            Emit(EventType::ERROR, &result.GetError());
            return result;
        }
        if (GetState() == State::BUFFERING) {
            BeginBuffering();
        } else {
            EndBuffering();
        }
        if (loops != loops_) {
            Emit(EventType::LOOPED);
        } else if (
            type == EventType::UPDATED && state != State::ENDED && GetState() == State::ENDED) {
            Emit(EventType::ENDED);
        } else if (
            type != EventType::UPDATED || state != GetState() || position != position_ ||
            frame != image_.get()) {
            Emit(type);
        }
        return result;
    }

    /** @brief Coalesce multiple range reads and retries within one operation. */
    void BeginBuffering() noexcept {
        if (!std::exchange(buffering_, true)) {
            Emit(EventType::BUFFERING);
        }
    }

    /** @brief Report recovery only when the operation succeeded and audio can progress. */
    void EndBuffering() noexcept {
        if (std::exchange(buffering_, false)) {
            Emit(EventType::BUFFERED);
        }
    }

    /** @brief Report a snapshot without retaining or copying pixel data. */
    void Emit(EventType type, const Error* error = nullptr) const noexcept {
        Notify(
            options_.on_event_,
            {type,
             GetState(),
             position_,
             reader_ ? Info().duration_ : std::nullopt,
             image_.get(),
             error});
    }

    /** @brief Adopt the control thread's observer. */
    void SetOnEvent(VideoPlaybackCallback callback) {
        buffering_         = false;
        options_.on_event_ = std::move(callback);
    }

    /** @brief Adapt subsequent frames when the destination renderer changes. */
    void SetFrameOutput(FrameOutput output) noexcept {
        reader_->SetFrameOutput(output);
    }

    /** @brief Preserve the timeline position and avoid new demux or audio operations. */
    Result<VideoFramePtr> RefreshFrame() {
        if (!image_) {
            return Result<VideoFramePtr>::Success({});
        }
        auto frame = reader_->RefreshFrame();
        if (frame && frame.GetValue() && frame.GetValue()->timestamp_ == image_->timestamp_) {
            image_ = frame.GetValue();
        }
        return frame ? Result<VideoFramePtr>::Success(image_) : std::move(frame);
    }

    /** @brief Retain the current image for the caller. */
    VideoFramePtr CurrentFrame() const noexcept {
        return image_;
    }

    /**
     * @brief Set the persistent volume and update an existing voice.
     * @param gain Linear amplitude.
     */
    void SetVolume(float gain) {
        CheckVolume(gain);
        options_.volume_ = gain;
        if (voice_ != kInvalidAudioVoice) {
            audio_->SetVolume(voice_, muted_ ? 0.0f : gain);
        }
    }

    /**
     * @brief Mute the voice without changing the transport clock.
     * @param muted True to make the mixer voice silent.
     */
    void SetMuted(bool muted) {
        muted_ = muted;
        SetVolume(options_.volume_);
    }

    /**
     * @brief Configure whether playback repeats.
     * @param loop True to loop.
     */
    void SetLooping(bool loop) noexcept {
        options_.loop_ = loop;
    }

    /**
     * @brief Advance the audio or monotonic clock and decode the visible frame.
     * @param allowLoop True when reaching the end should restart playback.
     * @return Frame covering the latest playback time.
     */
    VideoFramePtr Update(bool allowLoop = true) {
        if (!IsRunning()) {
            return image_;
        }
        try {
            auto time = ClockPosition();
            // Delayed audio begins only when the transport reaches its original timestamp.
            if (!audio_running_ && position_ < Info().audio_start_ && time >= Info().audio_start_) {
                position_ = Info().audio_start_;
                StartSound();
                if (audio_running_) {
                    state_ = State::BUFFERING;
                    time   = position_;
                }
            }
            Present(Info().duration_ ? std::min(time, *Info().duration_) : time);
            // Probe-derived container duration is a fallback when the track has no own duration.
            const auto lastEnd =
                image_
                    ? MediaTime(av_sat_add64(image_->timestamp_.count(), image_->duration_.count()))
                    : MediaTime{};
            const auto end = Info().duration_.value_or(lastEnd);
            if (time >= end && (Info().duration_ || reader_->AtEnd())) {
                Pause(false);
                position_ = end;
                state_    = State::ENDED;
                if (allowLoop && options_.loop_ && end > MediaTime::zero()) {
                    Play();
                    ++loops_;
                }
            }
        } catch (...) {
            ReleaseVoice();
            audio_.reset();
            state_ = State::PAUSED;
            throw;
        }
        return image_;
    }

    /**
     * @brief Query the current transport state.
     * @return Most recently observed state.
     */
    State GetState() const noexcept {
        return scrub_resume_ ? State::SCRUBBING : state_;
    }

    /**
     * @brief Query the current transport position.
     * @return Container-relative position.
     */
    MediaTime Position() const noexcept {
        return position_;
    }

    /** @brief Read the loop counter on the transport thread. */
    std::uint64_t LoopCount() const noexcept {
        return loops_;
    }

    /**
     * @brief Query video and paired audio metadata.
     * @return Borrowed source metadata.
     */
    const VideoInfo& Info() const noexcept {
        return reader_->Info();
    }

private:

    /** @brief Clamp a nonnegative position to the known end of the source. */
    MediaTime ClampTime(MediaTime time) const noexcept {
        return Info().duration_ ? std::min(time, *Info().duration_) : time;
    }

    /** @brief Align the paused audio voice after an exact change of position. */
    void RepositionSound() {
        audio_finished_ = false;
        if (voice_ != kInvalidAudioVoice) {
            const auto offset   = AudioOffset();
            const auto duration = Info().audio_duration_;
            if ((!duration || offset < *duration) &&
                !audio_->Seek(voice_, std::chrono::duration<double>(offset).count())) {
                ReleaseVoice();
                audio_.reset();
            }
        }
    }

    /**
     * @brief Decode a new preview and commit the matching transport position.
     * @param time Container-relative position.
     */
    void Present(MediaTime time) {
        auto decoded = reader_->FrameAt(time);
        if (!decoded) {
            throw std::move(decoded).GetError();
        }
        image_    = std::move(decoded).GetValue();
        position_ = time;
    }

    /**
     * @brief Start or resume audio when the cursor lies within the paired track.
     */
    void StartSound() {
        const auto& info = Info();
        if (!options_.sound_ || !info.audio_track_ || position_ < info.audio_start_ ||
            (info.duration_ && position_ >= *info.duration_) || audio_finished_) {
            return;
        }
        const auto offset = AudioOffset();
        if (info.audio_duration_ && offset >= *info.audio_duration_) {
            return;
        }
        if (!audio_ && Audio::IsCurrentSystemSupported() != SystemSupport::SUPPORTED) {
            throw Error{Error::Code::UNSUPPORTED, "Native audio output is unavailable"};
        }
        auto started = Detail::Run(Error::Code::AUDIO_DEVICE, [&] {
            if (!audio_) {
                audio_ = std::make_unique<AudioContext>(1);
            }
            audio_->Start();
            if (voice_ == kInvalidAudioVoice) {
                auto downloader = std::holds_alternative<std::string>(source_.Get())
                                      ? std::make_shared<Net::HttpDownloader>()
                                      : nullptr;
                voice_          = audio_->PlayReader(
                    [source     = source_,
                     track      = info.audio_track_,
                     downloader = std::move(downloader)](Common::StopToken stop) {
                        if (const auto* path = std::get_if<std::filesystem::path>(&source.Get())) {
                            return std::make_unique<AudioReader>(*path, track, stop);
                        }
                        if (const auto* bytes =
                                std::get_if<MediaSource::SharedBytes>(&source.Get())) {
                            return std::make_unique<AudioReader>(std::span(**bytes), track, stop);
                        }
                        auto remote = Detail::Run(Error::Code::NETWORK, [&] {
                            return AudioReader::OpenUrl(
                                *downloader,
                                std::get<std::string>(source.Get()),
                                Net::RequestOptions{
                                             .timeout_ = source.RequestTimeout(), .stop_token_ = stop},
                                track);
                        });
                        Detail::CheckStop(stop);
                        if (!remote) {
                            throw std::move(remote).GetError();
                        }
                        return std::move(remote).GetValue();
                    },
                    {.gain_ = muted_ ? 0.0f : options_.volume_, .start_paused_ = true},
                    options_.decode_.stop_);
                if (voice_ == kInvalidAudioVoice ||
                    (offset > MediaTime::zero() &&
                     !audio_->Seek(voice_, std::chrono::duration<double>(offset).count()))) {
                    throw Error{Error::Code::DECODE, "Could not position the video audio track"};
                }
            }
            if (!audio_->Resume(voice_)) {
                throw Error{Error::Code::DECODE, "Could not start the video audio track"};
            }
        });
        if (!started) {
            ReleaseVoice();
            audio_.reset();
            throw std::move(started).GetError();
        }
        audio_running_ = true;
    }

    /**
     * @brief Calculate the source position of the muxed audio track.
     * @return Nonnegative offset from the start of audio.
     */
    MediaTime AudioOffset() const noexcept {
        return std::max(
            MediaTime::zero(),
            MediaTime(av_sat_sub64(position_.count(), Info().audio_start_.count())));
    }

    /**
     * @brief Read the active clock. A buffering voice freezes the video cursor.
     * @return Nondecreasing playback time.
     */
    MediaTime ClockPosition() {
        const auto now     = Clock::now();
        const auto elapsed = std::chrono::duration_cast<MediaTime>(now - wall_);
        wall_              = now;
        if (!audio_running_) {
            state_ = State::PLAYING;
            return MediaTime(av_sat_add64(position_.count(), elapsed.count()));
        }
        if (audio_->DeviceStatus().state_ == AudioDeviceStatus::State::FAILED) {
            throw Error{Error::Code::AUDIO_DEVICE, "The video audio device stopped responding"};
        }
        const auto status = audio_->Status(voice_);
        if (!status || status->state_ == AudioProgress::State::FAILED) {
            if (status && status->error_) {
                Detail::CheckStop(options_.decode_.stop_);
                try {
                    std::rethrow_exception(status->error_);
                } catch (const Net::Error& error) {
                    throw Error{Error::Code::NETWORK, error.what()};
                }
            }
            throw Error{Error::Code::DECODE, "The video audio track failed"};
        }
        if (status->state_ == AudioProgress::State::BUFFERING ||
            status->state_ == AudioProgress::State::PAUSED) {
            state_ = State::BUFFERING;
            return position_;
        }
        const auto samples =
            std::chrono::duration_cast<MediaTime>(std::chrono::duration<double>(status->position_));
        const auto time = std::max(
            position_, MediaTime(av_sat_add64(Info().audio_start_.count(), samples.count())));
        if (status->state_ == AudioProgress::State::FINISHED) {
            ReleaseVoice();
            audio_finished_ = true;
        }
        state_ = State::PLAYING;
        return time;
    }

    /**
     * @brief Remove a completed or failed audio voice.
     */
    void ReleaseVoice() {
        if (voice_ != kInvalidAudioVoice) {
            audio_->Destroy(std::exchange(voice_, kInvalidAudioVoice));
        }
        audio_running_ = false;
    }

    MediaSource                  source_;  ///< One owned source shared with the paired audio track.
    VideoPlayerOptions           options_;  ///< Persistent playback settings.
    std::unique_ptr<VideoReader> reader_;   ///< Video cursor, used on the owner thread.
    std::unique_ptr<AudioContext> audio_;   ///< Audio output created on first audible play.
    AudioVoiceId        voice_{kInvalidAudioVoice};  ///< Active audio voice, when present.
    VideoFramePtr       image_;                      ///< Last image returned to the render loop.
    MediaTime           position_{};  ///< Transport position on the shared media timeline.
    Clock::time_point   wall_{};      ///< Last monotonic synchronization point.
    State               state_{State::PAUSED};  ///< Most recent transport state.
    std::optional<bool> scrub_resume_;          ///< Play intent while the audio clock is suspended.
    bool                buffering_{};  ///< An input or audio wait was reported to the observer.
    std::uint64_t       loops_{};               ///< Completed loop restarts for the observer.
    bool                audio_finished_{};      ///< Whether this pass has already played all audio.
    bool                audio_running_{};       ///< Whether the active voice is driving the clock.
    bool                muted_{};  ///< Whether the selected voice is temporarily silent.
};

/**
 * @brief Open the local movie with an explicit failure result.
 * @param path Source file.
 * @param options Initial playback controls.
 * @return Paused player or a typed initialization error.
 */
Result<std::unique_ptr<VideoPlayer>> VideoPlayer::Open(
    const std::filesystem::path& path,
    const VideoPlayerOptions&    options) {
    return OpenSource(MediaSource::File(path), options);
}

/**
 * @brief Prepare a paused playback session for any supported source.
 * @param source Owned file, memory or HTTP(S) source to retain.
 * @param options Initial decoder and playback settings.
 * @return Paused player or typed failure.
 */
Result<std::unique_ptr<VideoPlayer>> VideoPlayer::OpenSource(
    const MediaSource&        source,
    const VideoPlayerOptions& options) {
    Notify(options.on_event_, {.type_ = EventType::OPENING});
    auto result = Detail::Run(Error::Code::INPUT, [&] {
        return std::unique_ptr<VideoPlayer>(
            new VideoPlayer(std::make_unique<Impl>(source, options)));
    });
    if (result) {
        result.GetValue()->impl_->EndBuffering();
        result.GetValue()->impl_->Emit(EventType::READY);
    } else {
        if (result.GetError().code_ == Error::Code::NETWORK) {
            Notify(
                options.on_event_,
                {.type_ = EventType::BUFFER_FAILED, .error_ = &result.GetError()});
        }
        Notify(options.on_event_, {.type_ = EventType::ERROR, .error_ = &result.GetError()});
    }
    return result;
}

/**
 * @brief Probe and prepare a video on a background worker.
 * @param path Owned source path.
 * @param options Settings copied into the task.
 * @return Future with the open result.
 */
std::future<Result<std::unique_ptr<VideoPlayer>>> VideoPlayer::OpenAsync(
    std::filesystem::path path,
    VideoPlayerOptions    options) {
    return Detail::RunAsync([path = std::move(path), options] { return Open(path, options); });
}

/**
 * @brief Prepare a source asynchronously.
 * @param source Source retained by the task.
 * @param options Initial decoder and playback settings.
 * @return Future containing the paused player or a failure.
 */
std::future<Result<std::unique_ptr<VideoPlayer>>> VideoPlayer::OpenSourceAsync(
    MediaSource        source,
    VideoPlayerOptions options) {
    return Detail::RunAsync([source = std::move(source), options = std::move(options)] {
        return OpenSource(source, options);
    });
}

/**
 * @brief Adopt a prepared playback session.
 * @param impl Owned decoder and playback state.
 */
VideoPlayer::VideoPlayer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {
}

/**
 * @brief Release decoding and device resources.
 */
VideoPlayer::~VideoPlayer() = default;

/**
 * @brief Start or resume transport.
 * @return Device startup or seek outcome.
 */
Result<> VideoPlayer::Play() {
    return impl_->Control(Error::Code::AUDIO_DEVICE, [&] { impl_->Play(); });
}

/**
 * @brief Freeze playback and audio.
 * @return Result of sampling the transport before freezing it.
 */
Result<> VideoPlayer::Pause() {
    return impl_->Control(Error::Code::DECODE, [&] { impl_->Pause(true); });
}

/**
 * @brief Pause and rewind the current input.
 * @return Result of preparing the initial preview.
 */
Result<> VideoPlayer::Stop() {
    return impl_->Control(
        Error::Code::DECODE,
        [&] {
            impl_->Pause(false);
            impl_->Seek(MediaTime{});
        },
        EventType::SEEKED);
}

/**
 * @brief Change the preview position.
 * @param time Source position relative to the start.
 * @return Outcome of updating the preview.
 */
Result<> VideoPlayer::Seek(MediaTime time) {
    return impl_->Control(Error::Code::DECODE, [&] { impl_->Seek(time); }, EventType::SEEKED);
}

/** @brief Add a signed offset safely even at the limits of MediaTime. */
Result<> VideoPlayer::SeekBy(MediaTime delta) {
    return Seek(
        MediaTime(std::max<std::int64_t>(0, av_sat_add64(Position().count(), delta.count()))));
}

/** @brief Restart the timeline and resume transport. */
Result<> VideoPlayer::Replay() {
    return impl_->Control(
        Error::Code::DECODE,
        [&] {
            impl_->Pause(false);
            impl_->Seek(MediaTime{});
            impl_->Play();
        },
        EventType::SEEKED);
}

/** @brief Step exactly one presentation frame while audio is paused. */
Result<bool> VideoPlayer::StepForward() {
    return impl_->Control(Error::Code::DECODE, [&] { return impl_->StepForward(); });
}

/** @brief Suspend transport for a series of preview requests. */
Result<> VideoPlayer::BeginScrub() {
    return impl_->Control(Error::Code::AUDIO_DEVICE, [&] { impl_->BeginScrub(); });
}

/** @brief Preview a drag position without moving the audio voice. */
Result<VideoFramePtr> VideoPlayer::ScrubTo(MediaTime time, Common::StopToken stop) {
    return impl_->Control(Error::Code::DECODE, [&] { return impl_->ScrubTo(time, stop); });
}

/** @brief Commit the final precise position and resume if requested. */
Result<> VideoPlayer::EndScrub(MediaTime time) {
    return Seek(time);
}

/** @brief Install a playback observer for subsequent operations. */
void VideoPlayer::SetOnEvent(VideoPlaybackCallback callback) {
    impl_->SetOnEvent(std::move(callback));
}

/** @brief Retain the current image for the caller without decoding. */
VideoFramePtr VideoPlayer::CurrentFrame() const noexcept {
    return impl_->CurrentFrame();
}

/**
 * @brief Update the mix gain.
 * @param gain Linear amplitude in [0, 4].
 * @return Success or invalid gain.
 */
Result<> VideoPlayer::SetVolume(float gain) {
    return impl_->Control(Error::Code::AUDIO_DEVICE, [&] { impl_->SetVolume(gain); });
}

/**
 * @brief Mute or restore the voice without replacing its audio clock.
 * @param muted True for silence.
 */
void VideoPlayer::SetMuted(bool muted) {
    impl_->SetMuted(muted);
}

/**
 * @brief Configure repeating playback.
 * @param loop True to replay at the end.
 */
void VideoPlayer::SetLooping(bool loop) noexcept {
    impl_->SetLooping(loop);
}

/**
 * @brief Get the image matching the current playback position.
 * @return Shared image or a playback error.
 */
Result<VideoFramePtr> VideoPlayer::Update() {
    return impl_->Control(Error::Code::DECODE, [&] { return impl_->Update(); });
}

/**
 * @brief Read the current transport status.
 * @return Most recently observed playback state.
 */
VideoPlayer::State VideoPlayer::GetState() const noexcept {
    return impl_->GetState();
}

/**
 * @brief Read the current timeline position.
 * @return Last observed position.
 */
MediaTime VideoPlayer::Position() const noexcept {
    return impl_->Position();
}

/** @brief Inspect automatic restarts since the source opened. */
std::uint64_t VideoPlayer::LoopCount() const noexcept {
    return impl_->LoopCount();
}

/**
 * @brief Get video source metadata.
 * @return Metadata from the player-owned reader.
 */
const VideoInfo& VideoPlayer::Info() const noexcept {
    return impl_->Info();
}

/** @brief Select storage for subsequent pictures. */
void VideoPlayer::SetFrameOutput(FrameOutput output) noexcept {
    impl_->SetFrameOutput(output);
}

/** @brief Rebuild only the current display representation. */
Result<VideoFramePtr> VideoPlayer::RefreshFrame() {
    return impl_->RefreshFrame();
}

}  // namespace XOS::AV

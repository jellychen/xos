/**
 * @file media.cc
 * @brief Windows and Linux playback through the shared AV and Audio components.
 */
#include "media.h"

#if defined(XOS_POCKET_AV)
#include <components/av/audio/audio-context.h>
#include <components/av/audio/audio-reader.h>
#include <components/av/video/video-player.h>
#include <include/core/SkBitmap.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#endif

namespace XOS::PocketFolder::Platform {

#if defined(XOS_POCKET_AV)
namespace {

/** @brief Copy only changed RGBA frames, scaled to the presentation area. */
sk_sp<SkImage> Raster(const AV::VideoFrame& frame, int edge) {
    if (frame.width_ < 1 || frame.height_ < 1 || frame.stride_ < 1 ||
        frame.width_ > frame.stride_ / 4 ||
        frame.pixels_.size() / frame.stride_ < static_cast<std::size_t>(frame.height_)) {
        return {};
    }
    const double scale = std::min(1.0, double(edge) / std::max(frame.width_, frame.height_));
    const int    w     = std::max(1, static_cast<int>(frame.width_ * scale));
    const int    h     = std::max(1, static_cast<int>(frame.height_ * scale));
    const auto   info  = SkImageInfo::Make(
        frame.width_,
        frame.height_,
        kRGBA_8888_SkColorType,
        frame.opaque_ ? kOpaque_SkAlphaType : kUnpremul_SkAlphaType);
    SkPixmap pixels(info, frame.pixels_.data(), frame.stride_);
    SkBitmap resized;
    if (!resized.tryAllocPixels(info.makeWH(w, h)) ||
        !pixels.scalePixels(resized.pixmap(), SkSamplingOptions(SkFilterMode::kLinear))) {
        return {};
    }
    resized.setImmutable();
    return resized.asImage();
}

/** @brief One worker owns the decoder and output device, including seeks. */
class Decoder final {
public:

    /** @brief Probe without starting the audio device. */
    bool Open(std::vector<std::byte> data, bool video) {
        if (video) {
            auto result = AV::VideoPlayer::OpenSource(AV::MediaSource::Memory(std::move(data)));
            if (!result) {
                return false;
            }
            movie_ = std::move(result).GetValue();
            duration_ =
                std::chrono::duration<double>(movie_->Info().duration_.value_or(AV::MediaTime{}))
                    .count();
        } else {
            audio_ = std::move(data);
            const AudioReader reader{std::span<const std::byte>(audio_)};
            duration_ = reader.Info().duration_.value_or(0);
        }
        return duration_ > 0;
    }

    /** @brief Apply the latest transport request, retaining one decoded picture. */
    bool Advance(bool playing, double seek, int edge, Playback& next) {
        next.duration_ = duration_;
        if (movie_) {
            if (seek >= 0 && !movie_->Seek(
                                 std::chrono::duration_cast<AV::MediaTime>(
                                     std::chrono::duration<double>(seek)))) {
                return false;
            }
            if (playing != active_ && !(playing ? movie_->Play() : movie_->Pause())) {
                return false;
            }
            auto result = movie_->Update();
            if (!result) {
                return false;
            }
            if (auto frame = result.GetValue(); frame && frame != last_) {
                next.frame_ = Raster(*frame, edge);
                if (!next.frame_) {
                    return false;
                }
                last_ = frame;
            }
            next.position_ = std::chrono::duration<double>(movie_->Position()).count();
            next.ended_    = movie_->GetState() == AV::VideoPlaybackState::ENDED;
        } else {
            if (playing && !output_) {
                output_ = std::make_unique<AudioContext>(1);
                AudioPlayOptions options;
                options.start_paused_ = true;
                auto voice = output_->TryPlayMemory(std::span<const std::byte>(audio_), options);
                if (!voice) {
                    return false;
                }
                id_ = voice.GetValue();
                output_->Start();
                if (seek < 0) {
                    seek = position_;
                }
            }
            if (seek >= 0) {
                position_ = seek;
                if (output_ && !output_->Seek(id_, seek)) {
                    return false;
                }
            }
            if (output_ && active_ != playing &&
                !(playing ? output_->Resume(id_) : output_->Pause(id_))) {
                return false;
            }
            if (output_ && playing) {
                auto value = output_->Status(id_);
                if (!value || value->state_ == AudioProgress::State::FAILED) {
                    return false;
                }
                next.ended_ = value->state_ == AudioProgress::State::FINISHED;
                position_   = next.ended_ ? duration_ : value->position_;
                if (next.ended_) {
                    output_.reset();
                }
            }
            next.position_ = position_;
        }
        active_ = playing && !next.ended_;
        return true;
    }

private:

    std::unique_ptr<AV::VideoPlayer> movie_;
    AV::VideoFramePtr                last_;
    std::vector<std::byte>           audio_;
    std::unique_ptr<AudioContext>    output_;
    AudioVoiceId                     id_       = kInvalidAudioVoice;
    double                           position_ = 0, duration_ = 0;
    bool                             active_ = false;
};

}  // namespace

/** @brief Commands coalesce on a single worker. The UI thread never decodes video. */
struct MediaPlayer::State {
    std::mutex              mutex_;
    std::condition_variable changed_;
    Playback                latest_;
    bool                    playing_ = false;
    double                  seek_    = -1;
    std::atomic<bool>       closed_{false};
    std::thread             worker_;

    /** @brief Stop reads before releasing the workspace binding. */
    ~State() {
        {
            std::lock_guard guard(mutex_);
            closed_.store(true);
        }
        changed_.notify_one();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    /** @brief Feed the memory-source API in bounded chunks with cancellation between reads. */
    bool Run(const MediaSource& source, int edge) {
        if (source.size_ <= 0 || source.size_ > 128 * 1024 * 1024 || !source.read_) {
            return false;
        }
        std::vector<std::byte> data(static_cast<std::size_t>(source.size_));
        for (std::size_t offset = 0; offset < data.size();) {
            const auto count = std::min<std::size_t>(256 * 1024, data.size() - offset);
            if (closed_.load() ||
                !source.read_(
                    offset, {reinterpret_cast<unsigned char*>(data.data() + offset), count})) {
                return false;
            }
            offset += count;
        }
        Decoder decoder;
        if (!decoder.Open(std::move(data), source.video_)) {
            return false;
        }
        std::unique_lock guard(mutex_);
        while (!closed_.load()) {
            const bool   play = playing_;
            const double seek = std::exchange(seek_, -1);
            guard.unlock();
            Playback next;
            if (!decoder.Advance(play, seek, edge, next)) {
                return false;
            }
            guard.lock();
            if (seek_ >= 0 || play != playing_) {
                continue;
            }
            if (next.ended_) {
                playing_ = false;
            }
            if (!next.frame_) {
                next.frame_ = std::move(latest_.frame_);
            }
            latest_            = std::move(next);
            const bool running = playing_;
            auto       dirty = [&] { return closed_.load() || playing_ != running || seek_ >= 0; };
            if (running) {
                changed_.wait_for(guard, std::chrono::milliseconds(source.video_ ? 12 : 40), dirty);
            } else {
                changed_.wait(guard, dirty);
            }
        }
        return true;
    }
};

MediaPlayer::MediaPlayer(MediaSource source, int edge) : state_(std::make_unique<State>()) {
    try {
        state_->worker_ = std::thread([state = state_.get(), source = std::move(source), edge] {
            try {
                if (state->Run(source, edge)) {
                    return;
                }
            } catch (const std::exception&) {
                // The audio component reports probe and device failures by exception.
            }
            std::lock_guard guard(state->mutex_);
            state->latest_.failed_ = true;
        });
    } catch (const std::system_error&) {
        state_->latest_.failed_ = true;
    }
}

Playback MediaPlayer::Poll() {
    std::lock_guard guard(state_->mutex_);
    auto            result = state_->latest_;
    state_->latest_.frame_.reset();
    return result;
}

void MediaPlayer::Play(bool enabled) {
    std::lock_guard guard(state_->mutex_);
    state_->playing_ = enabled;
    state_->changed_.notify_one();
}

void MediaPlayer::Seek(double seconds) {
    std::lock_guard guard(state_->mutex_);
    state_->latest_.ended_ = false;
    state_->seek_          = seconds;
    state_->changed_.notify_one();
}

#else
/** @brief A build without codecs retains the normal file export action. */
struct MediaPlayer::State {};

MediaPlayer::MediaPlayer(MediaSource, int) {
}

Playback MediaPlayer::Poll() {
    return {.failed_ = true};
}

void MediaPlayer::Play(bool) {
}

void MediaPlayer::Seek(double) {
}
#endif

MediaPlayer::~MediaPlayer() = default;
}  // namespace XOS::PocketFolder::Platform

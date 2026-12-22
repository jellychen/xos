/**
 * @file timeline.cc
 * @brief Resolves edit ranges and composes seekable output from local media.
 */

#include "timeline.h"
#include "media-input.h"
#include "timeline-time.h"

#include <algorithm>
#include <map>
#include <numeric>
#include <utility>

extern "C" {
#include <libavutil/imgutils.h>
}

namespace XOS::AV::Detail {
namespace {

constexpr std::size_t kCachedDecoders = 8;  // Limit open file and hardware contexts per preview.

/**
 * @brief Resolve a positive trim length against the source duration.
 * @param start Source start position.
 * @param requested Explicit range length, when supplied.
 * @param available Reported source length, when known.
 * @return Validated duration for the selected range.
 */
MediaTime ClipLength(
    MediaTime                start,
    std::optional<MediaTime> requested,
    std::optional<MediaTime> available) {
    if (start < MediaTime::zero()) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Clip start must be nonnegative"};
    }
    if (!available && !requested) {
        throw Error{
            Error::Code::INVALID_ARGUMENT, "Set a clip duration when the source length is unknown"};
    }
    if (available && start >= *available) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Clip starts beyond the end of its source"};
    }
    const auto length = requested ? *requested : *available - start;
    if (length <= MediaTime::zero() || (available && length > *available - start)) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Clip length is outside its source range"};
    }
    static_cast<void>(AddTime(start, length));
    return length;
}

/**
 * @brief Check each edge against the available time without adding untrusted durations.
 * @param fade Requested fade lengths.
 * @param length Duration after trimming and timeline clipping.
 */
void ValidateFade(ClipFade fade, MediaTime length) {
    if (fade.in_ < MediaTime::zero() || fade.out_ < MediaTime::zero() || fade.in_ > length ||
        fade.out_ > length - fade.in_) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Fades must fit within the trimmed clip"};
    }
}

/**
 * @brief Apply the same volume limits to embedded and independent audio.
 * @param gain Linear amplitude multiplier.
 */
void ValidateGain(float gain) {
    if (!(gain >= 0 && gain <= 4)) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Audio gain must be in [0, 4]"};
    }
}

/**
 * @brief Detect the ordinary full-canvas clip used by the original effect callback.
 * @param clip Prepared video clip.
 * @return True when there is no layer placement or opacity transformation.
 */
bool IsFullLayer(const VideoClip& clip) noexcept {
    const auto& p = clip.placement_;
    return clip.opacity_ == 1 && clip.fade_.in_ == MediaTime::zero() &&
           clip.fade_.out_ == MediaTime::zero() && p.x_ == 0 && p.y_ == 0 && p.width_ == 1 &&
           p.height_ == 1;
}

}  // namespace

/**
 * @brief Validate clip placement, index video intervals, and prepare audio ranges.
 * @param video Source video cuts and layers.
 * @param audio Independently placed audio clips.
 * @param settings Decoder, canvas and processing configuration.
 */
Timeline::Timeline(
    std::span<const VideoClip> video,
    std::span<const AudioClip> audio,
    const CompositionSettings& settings)
    : settings_(settings), width_(settings.width_), height_(settings.height_) {
    CheckStop(settings_.control_.stop_);
    if (video.empty() || settings_.frame_rate_ < 1 || settings_.frame_rate_ > 120 || width_ < 0 ||
        height_ < 0 || (width_ % 2 != 0) || (height_ % 2 != 0)) {
        throw Error{
            Error::Code::INVALID_ARGUMENT, "Timeline requires video clips and a valid canvas"};
    }
    video_.reserve(video.size());
    std::map<std::filesystem::path, VideoInfo> sources;  // Probe repeated inputs only once.
    for (const auto& clip : video) {
        VideoCompositor::Validate(clip.placement_, clip.opacity_);
        ValidateGain(clip.audio_gain_);
        if (clip.path_.empty()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "Video clip requires a source path"};
        }
        const auto path        = std::filesystem::absolute(clip.path_);
        auto [source, pending] = sources.try_emplace(path);
        if (pending) {
            auto probed = VideoReader::Probe(path, {.stop_ = settings_.control_.stop_});
            if (!probed) {
                throw std::move(probed).GetError();
            }
            source->second = std::move(probed).GetValue();
        }
        const auto& info   = source->second;
        const auto  length = ClipLength(clip.start_, clip.duration_, info.duration_);
        const auto  begin  = clip.at_.value_or(duration_);
        const auto  end    = AddTime(begin, length);
        ValidateFade(clip.fade_, length);
        ValidateFade(clip.audio_fade_, length);
        if (video_.empty()) {
            const bool rotate = info.rotation_ % 180 != 0;
            width_            = width_ != 0 ? width_ : (rotate ? info.height_ : info.width_) & ~1;
            height_           = height_ != 0 ? height_ : (rotate ? info.width_ : info.height_) & ~1;
        }
        video_.push_back({clip, begin, end, info.track_});
        video_.back().clip_.path_ = path;
        AddEmbeddedAudio(video_.back(), info);
        duration_ = std::max(duration_, end);
    }
    Check(
        av_image_get_buffer_size(AV_PIX_FMT_RGBA, width_, height_, 32),
        Error::Code::INVALID_ARGUMENT,
        "Validate timeline canvas size");
    for (const auto& clip : audio) {
        AddAudio(clip);
    }

    by_start_.resize(video_.size());
    std::iota(by_start_.begin(), by_start_.end(), std::size_t{});
    std::stable_sort(by_start_.begin(), by_start_.end(), [&](std::size_t a, std::size_t b) {
        return video_[a].begin_ < video_[b].begin_;
    });
    max_ends_.reserve(video_.size());
    MediaTime maxEnd{};
    for (const auto index : by_start_) {
        maxEnd = std::max(maxEnd, video_[index].end_);
        max_ends_.push_back(maxEnd);
    }
}

/**
 * @brief Read the prepared horizontal resolution.
 * @return Canvas pixel width.
 */
int Timeline::Width() const noexcept {
    return width_;
}

/**
 * @brief Read the prepared vertical resolution.
 * @return Canvas pixel height.
 */
int Timeline::Height() const noexcept {
    return height_;
}

/**
 * @brief Check for audio contributions after trimming and gain validation.
 * @return True if any clip can produce samples.
 */
bool Timeline::HasAudio() const noexcept {
    return !audio_.empty();
}

/**
 * @brief Get the exact end of the edit.
 * @return Timeline time, before frame-rate rounding.
 */
MediaTime Timeline::Duration() const noexcept {
    return duration_;
}

/**
 * @brief Count frame starts strictly before the timeline end.
 * @return Number of frames needed for constant-rate output.
 */
std::int64_t Timeline::FrameCount() const noexcept {
    return av_rescale_q_rnd(
        duration_.count(), kMediaTimeBase, {1, settings_.frame_rate_}, AV_ROUND_UP);
}

/**
 * @brief Invert the rounded-down timestamps emitted by RenderFrame().
 * @param time In-range scrub time.
 * @return Index of the covering output frame.
 */
std::int64_t Timeline::FrameIndex(MediaTime time) const noexcept {
    return av_rescale_q_rnd(
               time.count() + 1, kMediaTimeBase, {1, settings_.frame_rate_}, AV_ROUND_UP) -
           1;
}

/**
 * @brief Compose active pictures in layer order and apply the output effect.
 * @param index Index on the output frame grid.
 * @param stop Cancellation of the current request.
 * @return Immutable picture with output timing and dimensions.
 */
VideoFramePtr Timeline::RenderFrame(std::int64_t index, Common::StopToken stop) {
    CheckStop(settings_.control_.stop_);
    CheckStop(stop);
    if (!settings_.process_video_ && index == last_index_) {
        return last_frame_;
    }
    const AVRational grid{1, settings_.frame_rate_};
    const auto       at = MediaTime(av_rescale_q_rnd(index, grid, kMediaTimeBase, AV_ROUND_DOWN));
    const auto next = MediaTime(av_rescale_q_rnd(index + 1, grid, kMediaTimeBase, AV_ROUND_DOWN));
    const auto duration = (next < at ? duration_ : std::min(next, duration_)) - at;
    const auto start = std::upper_bound(max_ends_.begin(), max_ends_.end(), at) - max_ends_.begin();
    const auto firstFuture = std::upper_bound(
        by_start_.begin(), by_start_.end(), at, [&](MediaTime time, std::size_t clip) {
            return time < video_[clip].begin_;
        });
    const auto end = firstFuture - by_start_.begin();
    visible_.clear();
    for (auto i = start; i < end; ++i) {
        const auto clip = by_start_[i];
        if (video_[clip].end_ > at && video_[clip].clip_.opacity_ > 0) {
            visible_.push_back(clip);
        }
    }
    std::sort(visible_.begin(), visible_.end(), [&](std::size_t a, std::size_t b) {
        const auto layerA = video_[a].clip_.layer_;
        const auto layerB = video_[b].clip_.layer_;
        return layerA == layerB ? a < b : layerA < layerB;
    });
    while (video_readers_.size() > std::max(kCachedDecoders, visible_.size())) {
        video_readers_.pop_back();
    }

    const bool fullLayer = visible_.size() == 1 && IsFullLayer(video_[visible_.front()].clip_);
    const auto source    = fullLayer ? ReadLayer(visible_.front(), at, stop) : VideoFramePtr{};
    if (!settings_.process_video_ && source && source->opaque_ && source->width_ == width_ &&
        source->height_ == height_ && source->timestamp_ == at && source->duration_ == duration) {
        last_index_ = index;
        last_frame_ = source;
        return source;
    }

    // For an ordinary cut, preserve the pre-fit source passed to existing effect callbacks.
    std::shared_ptr<VideoFrame> canvas;
    VideoFramePtr               effectInput;
    if (settings_.process_video_ && fullLayer) {
        effectInput = source;
    } else if (fullLayer) {
        canvas = VideoCompositor::Canvas(width_, height_, at, duration);
        if (source) {
            compositor_.Paint(*canvas, *source, {}, 1, stop);
        }
    } else {
        canvas = VideoCompositor::Canvas(width_, height_, at, duration);
        for (const auto indexInEdit : visible_) {
            CheckStop(settings_.control_.stop_);
            const auto& layer = video_[indexInEdit];
            const auto& clip  = layer.clip_;
            const auto  fade  = FadeFactor(
                (at - layer.begin_).count(),
                (layer.end_ - at).count(),
                clip.fade_.in_.count(),
                clip.fade_.out_.count());
            const auto opacity = clip.opacity_ * fade;
            if (opacity == 0) {
                continue;
            }
            if (const auto picture = ReadLayer(indexInEdit, at, stop)) {
                compositor_.Paint(*canvas, *picture, clip.placement_, opacity, stop);
            }
        }
        effectInput = canvas;
    }
    if (settings_.process_video_) {
        CheckStop(stop);
        auto processed = Run(Error::Code::INTERNAL, [&] {
            return settings_.process_video_(at, std::move(effectInput));
        });
        if (!processed) {
            throw std::move(processed).GetError();
        }
        CheckStop(settings_.control_.stop_);
        CheckStop(stop);
        auto picture = std::move(processed).GetValue();
        if (!canvas || picture.get() != canvas.get()) {
            canvas = VideoCompositor::Canvas(width_, height_, at, duration);
            if (picture) {
                compositor_.Paint(*canvas, *picture, {}, 1, stop);
            }
        }
    } else {
        last_index_ = index;
        last_frame_ = canvas;
    }
    return canvas;
}

/**
 * @brief Read one input picture using the least-recently-used decoder cache.
 * @param clip Prepared clip index.
 * @param at Timeline presentation time.
 * @param stop Request cancellation passed to the active decoder.
 * @return Decoded picture in display orientation, if present at this time.
 */
VideoFramePtr Timeline::ReadLayer(std::size_t clip, MediaTime at, Common::StopToken stop) {
    CheckStop(stop);
    const auto& layer = video_[clip];
    auto        found =
        std::find_if(video_readers_.begin(), video_readers_.end(), [clip](const Reader& reader) {
            return reader.first == clip;
        });
    if (found == video_readers_.end()) {
        if (video_readers_.size() >= std::max(kCachedDecoders, visible_.size())) {
            video_readers_.pop_back();
        }
        auto opened = VideoReader::OpenWithCancellation(
            layer.clip_.path_,
            {.track_        = layer.track_,
             .acceleration_ = settings_.decode_acceleration_,
             .stop_         = settings_.control_.stop_},
            stop);
        if (!opened) {
            throw std::move(opened).GetError();
        }
        video_readers_.emplace_front(clip, std::move(opened).GetValue());
    } else {
        video_readers_.splice(video_readers_.begin(), video_readers_, found);
    }
    auto& reader  = *video_readers_.front().second;
    auto  picture = reader.FrameAtWithCancellation(layer.clip_.start_ + (at - layer.begin_), stop);
    if (!picture || (!picture.GetValue() && reader.AtEnd())) {
        video_readers_.pop_front();
        if (!picture) {
            throw std::move(picture).GetError();
        }
        throw Error{Error::Code::DECODE, "A video clip contains no pictures"};
    }
    return std::move(picture).GetValue();
}

/**
 * @brief Map the overlap of a clip and its source audio onto the timeline.
 * @param layer Trimmed video placement.
 * @param info Source audio timing and selected stream, if present.
 */
void Timeline::AddEmbeddedAudio(const TimelineVideo& layer, const VideoInfo& info) {
    if (!layer.clip_.include_audio_ || !info.audio_track_ || layer.clip_.audio_gain_ == 0) {
        return;
    }
    const auto sourceEnd  = layer.clip_.start_ + (layer.end_ - layer.begin_);
    const auto soundStart = std::max(layer.clip_.start_, info.audio_start_);
    if (soundStart >= sourceEnd) {
        return;
    }
    const auto streamStart = MediaTime(av_sat_sub64(soundStart.count(), info.audio_start_.count()));
    const auto length      = info.audio_duration_
                                 ? std::min(sourceEnd - soundStart, *info.audio_duration_ - streamStart)
                                 : sourceEnd - soundStart;
    if (length > MediaTime::zero()) {
        const auto at = layer.begin_ + (soundStart - layer.clip_.start_);
        ValidateFade(layer.clip_.audio_fade_, length);
        audio_.emplace_back(
            layer.clip_.path_,
            *info.audio_track_,
            at,
            at + length,
            streamStart,
            layer.clip_.audio_gain_,
            layer.clip_.audio_fade_);
    }
}

/**
 * @brief Validate and add an independent audio clip, bounded by the video timeline.
 * @param clip Audio path, source trim, output position and gain.
 */
void Timeline::AddAudio(const AudioClip& clip) {
    ValidateGain(clip.gain_);
    if (clip.at_ < MediaTime::zero() || clip.at_ >= duration_ || clip.path_.empty()) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Audio path or placement is invalid"};
    }
    const auto       path = std::filesystem::absolute(clip.path_);
    const MediaInput input(path, settings_.control_.stop_);
    const auto*      stream = input.Find(AVMEDIA_TYPE_AUDIO);
    if (!stream) {
        throw Error{Error::Code::NO_TRACK, "The audio clip has no audio track"};
    }
    auto available = TrackDuration(*stream);
    if (!available && input.Format()->duration > 0 &&
        input.Format()->duration > input.Start(*stream).count()) {
        available = MediaTime(av_sat_sub64(input.Format()->duration, input.Start(*stream).count()));
    }
    const auto length =
        std::min(ClipLength(clip.start_, clip.duration_, available), duration_ - clip.at_);
    ValidateFade(clip.fade_, length);
    if (clip.gain_ != 0) {
        audio_.emplace_back(
            path, stream->index, clip.at_, clip.at_ + length, clip.start_, clip.gain_, clip.fade_);
    }
}

/**
 * @brief Mix source clips and run the output audio effect for the requested sample block.
 * @param first Absolute first sample at 48 kHz.
 * @param stereo Space for complete interleaved stereo samples.
 */
void Timeline::RenderAudio(std::int64_t first, std::span<float> stereo) {
    CheckStop(settings_.control_.stop_);
    std::fill(stereo.begin(), stereo.end(), 0.0f);
    if (!HasAudio() || stereo.empty()) {
        return;
    }
    audio_scratch_.resize(stereo.size());
    for (auto& layer : audio_) {
        layer.Mix(stereo, audio_scratch_, first, settings_.control_.stop_);
    }
    if (settings_.process_audio_) {
        const auto at  = MediaTime(av_rescale_q(first, kPcmTimeBase, kMediaTimeBase));
        auto processed = Run(Error::Code::INTERNAL, [&] { settings_.process_audio_(at, stereo); });
        if (!processed) {
            throw std::move(processed).GetError();
        }
    }
    for (auto& sample : stereo) {
        sample = std::isnan(sample) ? 0.0f : std::clamp(sample, -1.0f, 1.0f);
    }
    CheckStop(settings_.control_.stop_);
}

}  // namespace XOS::AV::Detail

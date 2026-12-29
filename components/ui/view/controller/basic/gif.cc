/**
 * @file gif.cc
 * @brief Schedules GIF animation and composes immutable frames in the view tree.
 */

#include "gif.h"

#include "../../../assets/assets.h"

#include "../../attr/attributes.h"
#include "../../../renderer/gif-animation.h"
#include "../../../renderer/fit-rect.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSamplingOptions.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief XML property names.
 */
constexpr char kSourceAttribute[]       = "src";
constexpr char kAutoplayAttribute[]     = "autoplay";
constexpr char kLoopAttribute[]         = "loop";
constexpr char kPlaybackRateAttribute[] = "speed";
constexpr char kObjectFitAttribute[]    = "object-fit";

/**
 * @brief XML values for the encoded loop policy and image fitting.
 */
constexpr char kSourceLoop[] = "source";
constexpr char kCover[]      = "cover";
constexpr char kContain[]    = "contain";

/**
 * @brief Playback events emitted through the view tree.
 */
constexpr char kFinishedEvent[]      = "finished";
constexpr char kPlaybackErrorEvent[] = "playback-error";

/**
 * @brief Longest individual wait before recomputing a very slow playback deadline.
 */
constexpr auto kLongestWait = std::chrono::hours(24);

}

/**
 * @brief Construct an empty view with no frame work yet.
 */
GifView::GifView() : Element(true, false) {
}

/**
 * @brief Release the encoded asset and decoded frame.
 */
GifView::~GifView() = default;

/**
 * @brief Apply playback options and preserve inherited layout and visual attributes.
 * @param name Declarative property name.
 * @param value Borrowed property value.
 * @return True when valid.
 */
bool GifView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kSourceAttribute) {
        return LoadFile(std::filesystem::path(std::u8string(value.begin(), value.end())));
    }
    if (name == kAutoplayAttribute || name == kLoopAttribute) {
        if (name == kLoopAttribute && value == kSourceLoop) {
            SetLoop(std::nullopt);
            return true;
        }
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (name == kAutoplayAttribute) {
            SetAutoplay(*enabled);
        } else {
            SetLoop(*enabled);
        }
        return true;
    }
    if (name == kPlaybackRateAttribute) {
        const auto rate = Detail::ParseNumber(value);
        return rate && SetPlaybackRate(*rate);
    }
    if (name == kObjectFitAttribute) {
        if (value != kCover && value != kContain) {
            return false;
        }
        SetCover(value == kCover);
        return true;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Read a bounded local asset using the shared native filesystem API.
 * @param path Local GIF path.
 * @return True if the image is loaded.
 */
bool GifView::LoadFile(const std::filesystem::path& path) {
    const auto bytes = Assets::ReadFile(path, Detail::GifAnimation::max_encoded_bytes_);
    return bytes && LoadMemory(bytes.GetValue());
}

/**
 * @brief Retain a private copy of caller-owned GIF data.
 * @param bytes Encoded GIF.
 * @return True if the image is loaded.
 */
bool GifView::LoadMemory(std::span<const std::uint8_t> bytes) {
    return !bytes.empty() && bytes.size() <= Detail::GifAnimation::max_encoded_bytes_ &&
           LoadData(SkData::MakeWithCopy(bytes.data(), bytes.size()));
}

/**
 * @brief Replace the current asset only after the first new frame is decodable.
 * @param data Immutable encoded data.
 * @return True when the new asset was installed.
 */
bool GifView::LoadData(sk_sp<const SkData> data) {
    auto animation = Detail::GifAnimation::Load(std::move(data));
    if (!animation) {
        return false;
    }
    auto first = animation->Decode(0);
    if (!first) {
        return false;
    }
    animation_ = std::move(animation);
    image_     = std::move(first);
    elapsed_   = 0;
    frame_     = 0;
    SetState(
        autoplay_ && CanStartAnimation() && GetFrameCount() > 1 ? State::PLAYING : State::STOPPED);
    InvalidateMeasurement();
    Invalidate();
    return true;
}

/**
 * @brief Resume animation and request its next native frame.
 * @return True for an animation with multiple frames.
 */
bool GifView::Play() {
    if (!CanStartAnimation()) {
        return false;
    }
    if (GetFrameCount() <= 1) {
        return false;
    }
    if (state_ == State::PLAYING) {
        return true;
    }
    if ((state_ == State::FINISHED || state_ == State::ERROR || GetPosition() == GetDuration()) &&
        !Stop()) {
        return false;
    }
    SetState(State::PLAYING);
    Invalidate();
    return true;
}

/**
 * @brief Hold the displayed picture and unsubscribe from future frame preparation.
 */
void GifView::Pause() noexcept {
    if (state_ == State::PLAYING) {
        SetState(State::PAUSED);
    }
}

/**
 * @brief Stop the timeline and show its first frame.
 * @return True when rewound.
 */
bool GifView::Stop() {
    if (!animation_ || !ShowFrame(0)) {
        return false;
    }
    elapsed_ = 0;
    SetState(State::STOPPED);
    Invalidate();
    return true;
}

/**
 * @brief Show the frame at the requested time and begin a new loop sequence there.
 * @param position Offset within a single pass.
 * @return True when the requested position could be displayed.
 */
bool GifView::Seek(std::chrono::milliseconds position) {
    if (!animation_) {
        return false;
    }
    const auto next = std::clamp(position, std::chrono::milliseconds::zero(), GetDuration());
    if (!ShowFrame(animation_->FrameAt(next.count()))) {
        return false;
    }
    elapsed_ = next.count();
    if (state_ != State::PLAYING) {
        SetState(next.count() == 0 ? State::STOPPED : State::PAUSED);
    } else {
        last_tick_.reset();
    }
    Invalidate();
    return true;
}

/**
 * @brief Store the default state used on a subsequent load.
 * @param autoplay Whether to start playing newly loaded animated assets.
 */
void GifView::SetAutoplay(bool autoplay) noexcept {
    autoplay_ = autoplay;
}

/**
 * @brief Change repetition from the visible position onward.
 * @param loop Override when supplied.
 */
void GifView::SetLoop(std::optional<bool> loop) noexcept {
    if (loop_ != loop) {
        elapsed_ = Position();
        loop_    = loop;
        last_tick_.reset();
        if (state_ == State::PLAYING) {
            Invalidate();
        }
    }
}

/**
 * @brief Apply a positive finite multiplier and recompute the native deadline.
 * @param rate Requested speed multiplier.
 * @return True when valid.
 */
bool GifView::SetPlaybackRate(double rate) noexcept {
    if (!(rate > 0) || !std::isfinite(rate)) {
        return false;
    }
    if (rate_ != rate) {
        rate_ = rate;
        last_tick_.reset();
        if (state_ == State::PLAYING) {
            Invalidate();
        }
    }
    return true;
}

/**
 * @brief Change the fit policy independently of the natural layout size.
 * @param cover True to fill the viewport.
 */
void GifView::SetCover(bool cover) noexcept {
    if (cover_ != cover) {
        cover_ = cover;
        Invalidate();
    }
}

/**
 * @brief Query the active state.
 * @return Current playback state.
 */
GifView::State GifView::GetState() const noexcept {
    return state_;
}

/**
 * @brief Count frames indexed for the current asset.
 * @return Frame count or zero.
 */
int GifView::GetFrameCount() const noexcept {
    return animation_ ? animation_->GetFrameCount() : 0;
}

/**
 * @brief Read the currently displayed frame index.
 * @return Zero-based frame index or negative when empty.
 */
int GifView::GetCurrentFrame() const noexcept {
    return frame_;
}

/**
 * @brief Read the duration of one play-through.
 * @return Sum of frame delays in milliseconds.
 */
std::chrono::milliseconds GifView::GetDuration() const noexcept {
    return animation_ ? animation_->FrameEnd(GetFrameCount() - 1) : std::chrono::milliseconds{};
}

/**
 * @brief Read the visible time within the current pass.
 * @return Millisecond offset.
 */
std::chrono::milliseconds GifView::GetPosition() const noexcept {
    return std::chrono::milliseconds(static_cast<std::int64_t>(Position()));
}

/**
 * @brief Update scheduling after a state change.
 * @param state Next playback state.
 */
void GifView::SetState(State state) noexcept {
    state_ = state;
    last_tick_.reset();
    SetFrameUpdatesEnabled(state == State::PLAYING);
}

/**
 * @brief Replace the current immutable frame if its index changed.
 * @param index Target frame index.
 * @return True when the frame is displayed.
 */
bool GifView::ShowFrame(int index) {
    if (frame_ == index) {
        return true;
    }
    auto frame = animation_->Decode(index);
    if (!frame) {
        return false;
    }
    image_ = std::move(frame);
    frame_ = index;
    MarkPaintDirty();
    return true;
}

/**
 * @brief Normalize timeline time into the visible play-through.
 * @return Millisecond position including the last frame at an explicit endpoint.
 */
double GifView::Position() const noexcept {
    const double duration = GetDuration().count();
    if (duration == 0) {
        return 0;
    }
    if (state_ == State::FINISHED || (elapsed_ == duration && !last_tick_)) {
        return duration;
    }
    return std::fmod(elapsed_, duration);
}

/**
 * @brief Move directly to the currently visible GIF frame and schedule its successor.
 * @param now Timestamp from the native paint pass.
 * @return False because encoded deadlines control subsequent draws.
 */
bool GifView::OnFrame(Window::Clock::time_point now) {
    if (state_ != State::PLAYING) {
        return false;
    }
    const auto   previous = elapsed_;
    const double duration = GetDuration().count();
    if (last_tick_) {
        const std::chrono::duration<double, std::milli> delta = now - *last_tick_;
        const double                                    step = std::max(0.0, delta.count()) * rate_;
        elapsed_ += std::min(step, std::numeric_limits<double>::max() / 2);
    }
    const auto repetitions = loop_ ? (*loop_ ? -1 : 0) : animation_->GetRepetitionCount();
    const bool finished    = repetitions >= 0 && elapsed_ >= duration * (repetitions + 1.0);
    last_tick_             = now;
    if (repetitions < 0) {
        /*
         * An infinite animation needs only the phase within its current loop.
         */
        elapsed_ = std::fmod(elapsed_, duration);
    }
    const double position = finished ? duration : Position();
    const auto   frame    = animation_->FrameAt(position);
    if (!ShowFrame(frame)) {
        elapsed_ = previous;
        SetState(State::ERROR);
        static_cast<void>(EmitEvent(kPlaybackErrorEvent, static_cast<double>(frame)));
    } else if (finished) {
        elapsed_ = duration;
        SetState(State::FINISHED);
        static_cast<void>(EmitEvent(kFinishedEvent));
    } else {
        const double remaining = animation_->FrameEnd(frame).count() - position;
        const double limit     = std::chrono::duration<double, std::milli>(kLongestWait).count();
        const auto   wait      = std::chrono::milliseconds(
            static_cast<std::int64_t>(std::ceil(std::clamp(remaining / rate_, 1.0, limit))));
        InvalidateAt(now + wait);
    }
    return false;
}

/**
 * @brief Use the GIF size for intrinsic layout.
 * @return Source dimensions or an empty size.
 */
SkSize GifView::MeasureContent() const noexcept {
    return animation_ ? animation_->GetSize() : SkSize{};
}

/**
 * @brief Composite the current immutable frame through the active Skia renderer.
 * @param canvas Destination canvas.
 * @param bounds Local viewport.
 */
void GifView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (image_) {
        canvas.drawImageRect(
            image_,
            Detail::FitRect(MeasureContent(), bounds, cover_),
            SkSamplingOptions(SkFilterMode::kLinear));
    }
}

}

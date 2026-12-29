/**
 * @file gif-animation.cc
 * @brief Composes GIF frames with bounded pixel storage and exact disposal metadata.
 */

#include "gif-animation.h"

#include "include/codec/SkCodecAnimation.h"
#include "include/codec/SkEncodedImageFormat.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Upper bound on the number of pixels in any one composition.
 */
constexpr std::int64_t kMaxFramePixels = 16 * 1024 * 1024;

/**
 * @brief Upper bound on retained frame metadata for one image.
 */
constexpr int kMaxFrames = 16384;

/**
 * @brief Normalize zero-delay frames to a useful presentation interval.
 */
constexpr int kDefaultFrameDelayMs = 100;

}

/**
 * @brief Validate the GIF container and prepare a timeline without decoding all its pixels.
 * @param data Immutable encoded contents.
 * @return Owned animation or null on failure.
 */
std::unique_ptr<GifAnimation> GifAnimation::Load(sk_sp<const SkData> data) {
    if (!data || data->isEmpty() || data->size() > max_encoded_bytes_) {
        return {};
    }
    auto codec = SkCodec::MakeFromData(std::move(data));
    if (!codec || codec->getEncodedFormat() != SkEncodedImageFormat::kGIF) {
        return {};
    }
    const auto size = codec->dimensions();
    if (size.isEmpty() ||
        static_cast<std::int64_t>(size.width()) * size.height() > kMaxFramePixels) {
        return {};
    }
    const int count = codec->getFrameCount();
    if (count <= 0 || count > kMaxFrames) {
        return {};
    }
    auto animation   = std::make_unique<GifAnimation>();
    animation->info_ = SkImageInfo::MakeN32Premul(size.width(), size.height());
    animation->frames_.resize(count);
    animation->ends_.reserve(count);
    std::chrono::milliseconds elapsed{};
    for (int index = 0; index < count; ++index) {
        auto& frame = animation->frames_[index];
        if (!codec->getFrameInfo(index, &frame) || !frame.fFullyReceived ||
            frame.fRequiredFrame < SkCodec::kNoFrame || frame.fRequiredFrame >= index) {
            return {};
        }
        elapsed +=
            std::chrono::milliseconds(frame.fDuration > 0 ? frame.fDuration : kDefaultFrameDelayMs);
        animation->ends_.push_back(elapsed);
    }
    animation->source_repetitions_ = codec->getRepetitionCount();
    animation->codec_              = std::move(codec);
    return animation;
}

/**
 * @brief Resolve dependencies iteratively to avoid recursively decoding a long animation.
 * @param index Valid target frame index.
 * @return Immutable decoded image, or null if this frame cannot be composed.
 */
sk_sp<SkImage> GifAnimation::Decode(int index) {
    if (index < 0 || index >= GetFrameCount()) {
        return {};
    }
    if (index == prior_index_) {
        return SkImages::RasterFromBitmap(prior_);
    }

    std::vector<int> chain;
    int              base = SkCodec::kNoFrame;
    for (int frame = index; frame != SkCodec::kNoFrame;) {
        chain.push_back(frame);
        const auto required = frames_[frame].fRequiredFrame;
        if (required != SkCodec::kNoFrame && prior_index_ >= required && prior_index_ < frame) {
            base = prior_index_;
            break;
        }
        frame = required;
    }
    SkBitmap working;
    if (!working.tryAllocPixels(info_) ||
        (base != SkCodec::kNoFrame && !prior_.readPixels(working.pixmap()))) {
        return {};
    }
    for (auto next = chain.rbegin(); next != chain.rend(); ++next) {
        SkCodec::Options options;
        options.fFrameIndex = *next;
        options.fPriorFrame = base;
        if (codec_->getPixels(working.pixmap(), &options) != SkCodec::kSuccess) {
            return {};
        }
        base = *next;
    }
    working.setImmutable();
    auto image = SkImages::RasterFromBitmap(working);
    if (image &&
        frames_[index].fDisposalMethod != SkCodecAnimation::DisposalMethod::kRestorePrevious) {
        prior_       = std::move(working);
        prior_index_ = index;
    }
    return image;
}

/**
 * @brief Find the frame whose time interval contains the position.
 * @param milliseconds Position within one play-through.
 * @return Valid frame index, including the last frame at the exact end.
 */
int GifAnimation::FrameAt(double milliseconds) const noexcept {
    const auto frame = std::ranges::upper_bound(
        ends_, milliseconds, std::less<>{}, [](auto end) { return end.count(); });
    return std::min(static_cast<int>(frame - ends_.begin()), GetFrameCount() - 1);
}

/**
 * @brief Read a frame endpoint in the timeline.
 * @param index Valid frame number.
 * @return End time relative to animation start.
 */
std::chrono::milliseconds GifAnimation::FrameEnd(int index) const noexcept {
    return ends_[index];
}

/**
 * @brief Report the source canvas used by the GIF.
 * @return Unscaled logical size.
 */
SkSize GifAnimation::GetSize() const noexcept {
    return SkSize::Make(info_.width(), info_.height());
}

/**
 * @brief Count the frames with valid metadata.
 * @return Number of available frames.
 */
int GifAnimation::GetFrameCount() const noexcept {
    return static_cast<int>(frames_.size());
}

/**
 * @brief Report the file's repeat policy.
 * @return Extra play-throughs or negative for indefinite repetition.
 */
int GifAnimation::GetRepetitionCount() const noexcept {
    return source_repetitions_;
}

}

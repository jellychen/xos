/**
 * @file timeline-audio.cc
 * @brief Decodes and mixes a clip while supporting backwards and noncontiguous scrubbing.
 */

#include "timeline-audio.h"
#include "timeline-time.h"

#include <algorithm>
#include <utility>

namespace XOS::AV::Detail {

/**
 * @brief Convert clip timing to the project's common audio sample grid.
 * @param path Local audio source.
 * @param index Absolute audio stream index.
 * @param begin Output start.
 * @param end Output end.
 * @param source Audio stream offset.
 * @param gain Linear clip gain.
 * @param fade Validated fades relative to the audible range.
 */
TimelineAudio::TimelineAudio(
    const std::filesystem::path& path,
    int                          index,
    MediaTime                    begin,
    MediaTime                    end,
    MediaTime                    source,
    float                        gain,
    ClipFade                     fade)
    : path_(path),
      index_(index),
      begin_(Samples(begin)),
      end_(Samples(end)),
      start_(Samples(source)),
      gain_(gain),
      // Round absolute boundaries so adjacent fades meet on the same sample.
      fade_in_(Samples(begin + fade.in_) - begin_),
      fade_out_(end_ - Samples(end - fade.out_)) {
}

/**
 * @brief Add overlapping samples and retain the decoder for sequential reads.
 * @param mix Target interleaved stereo block.
 * @param scratch One temporary block.
 * @param first Absolute output sample frame.
 * @param stop Optional cancellation signal.
 */
void TimelineAudio::Mix(
    std::span<float>  mix,
    std::span<float>  scratch,
    std::int64_t      first,
    Common::StopToken stop) {
    const auto blockEnd = first + static_cast<std::int64_t>(mix.size() / kAudioChannelCount);
    const auto begin    = std::max(first, begin_);
    const auto end      = std::min(blockEnd, end_);
    if (begin >= end) {
        reader_.reset();
        return;
    }
    const auto offset = start_ + (begin - begin_);
    if (eof_ && offset >= *eof_) {
        return;
    }
    const auto requested = static_cast<std::size_t>(end - begin);
    auto       decoded   = Run(Error::Code::DECODE, [&] {
        if (!reader_) {
            reader_   = std::make_unique<AudioReader>(path_, index_, stop);
            position_ = 0;
        }
        if (offset != position_) {
            if (!std::in_range<std::size_t>(offset)) {
                throw Error{Error::Code::INVALID_ARGUMENT, "Audio source offset is too large"};
            }
            reader_->Seek(static_cast<std::size_t>(offset));
        }
        return reader_->Read(scratch.first(requested * kAudioChannelCount));
    });
    if (!decoded || stop.stop_requested()) {
        // A partially read clip cannot be reused at the last committed sample.
        reader_.reset();
        CheckStop(stop);
        throw std::move(decoded).GetError();
    }
    const auto frames = decoded.GetValue();
    position_         = offset + static_cast<std::int64_t>(frames);
    const auto out    = static_cast<std::size_t>(begin - first) * kAudioChannelCount;
    if (begin >= begin_ + fade_in_ && end <= end_ - fade_out_) {
        for (std::size_t sample = 0; sample < frames * kAudioChannelCount; ++sample) {
            mix[out + sample] += scratch[sample] * gain_;
        }
    } else {
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const auto at   = begin + static_cast<std::int64_t>(frame);
            const auto gain = gain_ * FadeFactor(at - begin_, end_ - at, fade_in_, fade_out_);
            const auto base = frame * kAudioChannelCount;
            for (std::size_t channel = 0; channel < kAudioChannelCount; ++channel) {
                mix[out + base + channel] += scratch[base + channel] * gain;
            }
        }
    }
    if (frames < requested) {
        eof_ = position_;
        reader_.reset();
    }
}

}  // namespace XOS::AV::Detail

/**
 * @file timeline-time.h
 * @brief Shares frame and sample time conversions across timeline operations.
 */

#ifndef XOS_AV_VIDEO_TIMELINE_TIME_H
#define XOS_AV_VIDEO_TIMELINE_TIME_H

#include "operation.h"
#include "video-info.h"
#include "../audio/audio-format.h"

namespace XOS::AV::Detail {

constexpr AVRational kPcmTimeBase{1, kAudioSampleRate};  ///< Output sample frame time base.

/**
 * @brief Convert timeline time to the nearest mixer sample.
 * @param time Position in microseconds.
 * @return Time in 48 kHz audio sample frames.
 */
inline std::int64_t Samples(MediaTime time) {
    return av_rescale_q(time.count(), kMediaTimeBase, kPcmTimeBase);
}

/**
 * @brief Evaluate a linear fade at an absolute picture or sample frame position.
 * @param elapsed Ticks from the inclusive layer start.
 * @param remaining Ticks until the exclusive layer end.
 * @param fadeIn Number of ticks in the rising edge, or zero to disable it.
 * @param fadeOut Number of ticks in the falling edge, or zero to disable it.
 * @return Multiplier in [0, 1], independent of seek order and audio block size.
 */
inline float FadeFactor(
    std::int64_t elapsed,
    std::int64_t remaining,
    std::int64_t fadeIn,
    std::int64_t fadeOut) noexcept {
    if (elapsed < fadeIn) {
        return static_cast<float>(elapsed) / static_cast<float>(fadeIn);
    }
    if (remaining < fadeOut) {
        return static_cast<float>(remaining) / static_cast<float>(fadeOut);
    }
    return 1;
}

/**
 * @brief Add two nonnegative timeline values with range validation.
 * @param begin Starting position.
 * @param length Nonnegative duration or offset.
 * @return Resulting time.
 */
inline MediaTime AddTime(MediaTime begin, MediaTime length) {
    if (begin < MediaTime::zero() || length < MediaTime::zero() ||
        length > MediaTime::max() - begin) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Clip timeline is out of range"};
    }
    return begin + length;
}

}  // namespace XOS::AV::Detail

#endif

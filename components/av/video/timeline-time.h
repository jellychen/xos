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

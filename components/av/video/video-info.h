/**
 * @file video-info.h
 * @brief Describes the primary video and its paired audio.
 */

#ifndef XOS_AV_VIDEO_INFO_H
#define XOS_AV_VIDEO_INFO_H

#include <chrono>
#include <optional>
#include <string>

namespace XOS::AV {

/**
 * @brief Local media time measured from the start of the container.
 */
using MediaTime = std::chrono::microseconds;

/**
 * @brief Video dimensions, codec, and track timing reported by the source.
 */
struct VideoInfo {
    int         track_{};                ///< Absolute video stream index.
    int         width_{};                ///< Coded width in pixels.
    int         height_{};               ///< Coded height in pixels.
    int         rotation_{};             ///< Counterclockwise display rotation in degrees.
    double      frame_rate_{};           ///< Nominal frames per second, or zero.
    std::string hardware_device_;        ///< Active decode device after reading a hardware frame.
    std::string codec_;                  ///< FFmpeg codec name.
    std::optional<MediaTime> duration_;  ///< End of the video on the media timeline.
    std::optional<int>       audio_track_;     ///< Primary audio stream index, if present.
    MediaTime                audio_start_{};   ///< Start of the audio on the media timeline.
    std::optional<MediaTime> audio_duration_;  ///< Duration relative to the audio track.
};

}  // namespace XOS::AV

#endif

/**
 * @file composition-settings.h
 * @brief Defines the output format of an edited timeline.
 */

#ifndef XOS_AV_VIDEO_COMPOSITION_SETTINGS_H
#define XOS_AV_VIDEO_COMPOSITION_SETTINGS_H

#include "composition-options.h"
#include "video-decode-options.h"
#include "video-frame.h"

#include <span>

namespace XOS::AV {

/**
 * @brief Shared timeline canvas, processing, and MP4 encoder configuration.
 */
struct CompositionSettings {
    Acceleration  decode_acceleration_{Acceleration::AUTO};  ///< Source decoder hardware policy.
    Acceleration  encode_acceleration_{Acceleration::AUTO};  ///< Output encoder hardware policy.
    int           width_{};         ///< Even output width, or zero to follow the first clip.
    int           height_{};        ///< Even output height, or zero to follow the first clip.
    int           frame_rate_{30};  ///< Output frames per second in [1, 120].
    int           video_bit_rate_{4000000};  ///< Target video rate in bits per second.
    std::string   video_encoder_;            ///< Optional FFmpeg encoder name, such as libx264.
    ExportControl control_;                  ///< Cancellation and progress callbacks.

    /**
     * @brief Optional effect called once per rendered frame with its output timestamp.
     * @details A plain full-canvas cut receives the source before fitting. Layered or faded frames
     * receive the composite. Return an RGBA image or a null image for black. Called on the
     * rendering thread.
     */
    std::function<VideoFramePtr(MediaTime, VideoFramePtr)> process_video_;

    /**
     * @brief Optional effect applied in place to the 48 kHz interleaved stereo mix.
     * @details The timestamp is the start of the block on the output timeline. The samples
     * are borrowed for the duration of the call on the rendering thread.
     */
    std::function<void(MediaTime, std::span<float>)> process_audio_;
};

}  // namespace XOS::AV

#endif

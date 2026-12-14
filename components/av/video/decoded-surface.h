/**
 * @file decoded-surface.h
 * @brief Retains FFmpeg picture storage or converts it for a CPU consumer.
 */

#ifndef XOS_AV_DECODED_SURFACE_H
#define XOS_AV_DECODED_SURFACE_H

#include "../audio/ffmpeg.h"
#include "video-decode-options.h"
#include "video-surface.h"
#if defined(XOS_AV_MEDIACODEC)
#include <atomic>
#endif
#if defined(XOS_AV_D3D11_SHARE)
#include "windows/shared-picture.h"
#endif

extern "C" {
#include <libswscale/swscale.h>
}

namespace XOS::AV::Detail {

/** @brief Per-reader conversion state, never accessed by a retained frame after delivery. */
struct VideoConverter {
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler_{nullptr, sws_freeContext};
#if defined(XOS_AV_D3D11_SHARE)
    SharedPictures              shared_pictures_;  ///< Reusable GPU bridge textures.
    std::shared_ptr<RgbaBridge> rgba_bridge_;  ///< Cached video processor for RGB-only consumers.
#endif
};

/** @brief One independently referenced decoded picture, with no dependency on a live reader. */
class DecodedSurface final : public VideoSurface {
public:

    /**
     * @brief Select the cheapest representation the caller can consume.
     * @param frame Decoded frame referenced for the duration of the call.
     * @param time Presentation timestamp.
     * @param duration Display duration.
     * @param rotation Counterclockwise rotation.
     * @param output Destination preference.
     * @param converter Reusable resources owned by the calling reader.
     * @return Independently retained frame.
     */
    static VideoFramePtr MakeFrame(
        const AVFrame&  frame,
        MediaTime       time,
        MediaTime       duration,
        int             rotation,
        FrameOutput     output,
        VideoConverter& converter);

    /** @brief Convert a retained surface after a renderer change or failed GPU import. */
    [[nodiscard]] Result<VideoFramePtr> ReadRgba() const override;

#if defined(XOS_AV_MEDIACODEC)
    /** @brief Release the display buffer to the Android surface exactly once. */
    [[nodiscard]] Result<> PresentToSurface() const override;
#endif

    /** @brief Borrow the original reference, including hardware context and frame properties. */
    [[nodiscard]] const AVFrame* DecoderFrame() const noexcept override {
        return frame_.get();
    }

private:

    /** @brief Retain a compatible surface without copying its planes. */
    static bool Share(
        const AVFrame&  picture,
        int             rotation,
        FrameOutput     output,
        VideoFrame&     image,
        VideoConverter& converter);

    XOS::Detail::FfmpegPtr<AVFrame, av_frame_free> frame_;  ///< Owns the borrowed planes or handle.
    XOS::Detail::FfmpegPtr<AVFrame, av_frame_free> mapped_;  ///< Optional direct DRM mapping.
#if defined(XOS_AV_MEDIACODEC)
    mutable std::atomic_flag submitted_{};  ///< Serialize presentation of a retained picture.
#endif
#if defined(XOS_AV_D3D11_SHARE)
    std::shared_ptr<void> shared_;  ///< Owns the exported decoder slice on Windows.
#endif
    MediaTime timestamp_{};  ///< Source clock position for readback.
    MediaTime duration_{};   ///< Original display interval.
};

}  // namespace XOS::AV::Detail

#endif

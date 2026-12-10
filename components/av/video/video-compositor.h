/**
 * @file video-compositor.h
 * @brief Resizes and blends video layers onto a shared SDR picture.
 */

#ifndef XOS_AV_VIDEO_COMPOSITOR_H
#define XOS_AV_VIDEO_COMPOSITOR_H

#include "video-frame.h"
#include "video-placement.h"
#include "common/thread/stop-token.h"

extern "C" {
#include <libswscale/swscale.h>
}

namespace XOS::AV::Detail {

/**
 * @brief CPU compositor with reusable storage for resized and unpadded images.
 */
class VideoCompositor final {
public:

    /**
     * @brief Check a normalized canvas rectangle and opacity.
     * @param placement Position and extent, within the canvas.
     * @param opacity Per-layer opacity in [0, 1].
     */
    static void Validate(const VideoPlacement& placement, float opacity);

    /**
     * @brief Make an opaque black canvas with scaler-safe padding.
     * @param width Canvas pixel width.
     * @param height Canvas pixel height.
     * @param timestamp Time at which the output picture is displayed.
     * @param duration Nominal display interval of the picture.
     * @return Mutable canvas owned by the render call.
     */
    static std::shared_ptr<VideoFrame>
    Canvas(int width, int height, MediaTime timestamp, MediaTime duration);

    /**
     * @brief Fit and blend one source into an opaque canvas.
     * @param canvas Output image into which the picture is blended.
     * @param source Borrowed straight-alpha RGBA pixels.
     * @param placement Viewport within the canvas.
     * @param opacity Per-layer opacity in [0, 1].
     * @param stop Optional cancellation for the rendered picture.
     */
    void Paint(
        VideoFrame&           canvas,
        const VideoFrame&     source,
        const VideoPlacement& placement,
        float                 opacity,
        Common::StopToken     stop = {});

private:

    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler_{nullptr, sws_freeContext};
    std::vector<std::uint8_t> scaled_;  ///< Aligned, resized foreground.
    std::vector<std::uint8_t> padded_;  ///< Reused backing when effect output has no tail padding.
};

}  // namespace XOS::AV::Detail

#endif

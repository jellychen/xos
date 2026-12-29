/**
 * @file video-presenter.h
 * @brief Caches the current frame for direct, tiled and raster drawing.
 */

#ifndef XOS_UI_VIDEO_PRESENTER_H
#define XOS_UI_VIDEO_PRESENTER_H

#include "../../view/controller/basic/video-playback-status.h"
#include <components/av/video/video-decode-options.h>
#include <components/av/video/video-surface.h>

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::UI::Detail {

/**
 * @brief One view's current picture, scoped to the active GPU rather than the window preference.
 */
class VideoPresenter final {
public:

    /**
     * @brief Replace the source picture and retire cached views only for a different frame.
     * @param frame Frame supplied for presentation.
     * @param refreshed Refreshed for frame.
     * @return True if the change to frame was accepted.
     */
    bool SetFrame(AV::VideoFramePtr frame, bool refreshed = false);

    /**
     * @brief Avoid exporting a GPU texture before the first paint of a raster window.
     * @param policy Policy for policy.
     * @param raster Raster for policy.
     */
    void SetPolicy(VideoPresentationPolicy policy, bool raster = false) noexcept {
        policy_ = policy;
        if (raster && AllowsCpu()) {
            output_ = AV::FrameOutput::RGBA;
        }
    }

    /**
     * @brief Whether CPU pixel access and texture uploads are permitted.
     * @return True when the requested capability is available.
     */
    [[nodiscard]] bool AllowsCpu() const noexcept {
        return policy_ == VideoPresentationPolicy::AUTO ||
               policy_ == VideoPresentationPolicy::COMPATIBLE;
    }

    /**
     * @brief Choose the representation for the next worker tick.
     * @return Frame format negotiated with the video decoder.
     */
    [[nodiscard]] AV::FrameOutput Output() const noexcept {
        if (policy_ == VideoPresentationPolicy::DIRECT) {
            return AV::FrameOutput::DIRECT;
        }
        if (!AllowsCpu() && output_ != AV::FrameOutput::SHARED_RGBA) {
            return AV::FrameOutput::PRESENTATION;
        }
        return output_;
    }

    /**
     * @brief Select the image for the actual canvas and report which path was used.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param status Status.
     * @param canRefresh Can refresh.
     * @return Image for this frame or a presentation error.
     */
    AV::Result<sk_sp<SkImage>>
    Image(SkCanvas& canvas, VideoPlaybackStatus& status, bool canRefresh = false);

    /**
     * @brief Retain the expected picture so a late request never replaces a newer seek.
     * @return Frame to present again, or null if no refresh is pending.
     */
    [[nodiscard]] AV::VideoFramePtr RefreshRequest() const noexcept {
        return refresh_ ? frame_ : nullptr;
    }

    /**
     * @brief A busy consumer can retry directly on the next display tick.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool RetryDraw() const noexcept {
        return retry_draw_;
    }

    /**
     * @brief Whether there is a frame to retain after a transport error.
     * @return True when the video presenter has frame.
     */
    [[nodiscard]] bool HasFrame() const noexcept {
        return frame_ != nullptr;
    }

private:

    /**
     * @brief Policy used by the video presenter.
     */
    VideoPresentationPolicy policy_{VideoPresentationPolicy::AUTO};

    /**
     * @brief Current decoded image.
     */
    AV::VideoFramePtr frame_;

    /**
     * @brief CPU pixels shared with Skia.
     */
    sk_sp<SkImage> raster_;

    /**
     * @brief One import or upload per picture and target context.
     */
    sk_sp<SkImage> texture_;

    /**
     * @brief Last good texture while waiting for this device.
     */
    sk_sp<SkImage> previous_;

    /**
     * @brief Bounded retries across consecutive busy pictures.
     */
    unsigned attempts_{};

    /**
     * @brief Re-export the retained decoder picture on the worker.
     */
    bool refresh_{};

    /**
     * @brief Retry a busy consumer on the device thread.
     */
    bool retry_draw_{};

    /**
     * @brief Stable identity across context replacement.
     */
    GrDirectContext::DirectContextID device_{};

    /**
     * @brief Next worker preference.
     */
    AV::FrameOutput output_{AV::FrameOutput::PRESENTATION};

    /**
     * @brief Remember incompatible imports.
     */
    AV::FrameOutput gpu_output_{AV::FrameOutput::PRESENTATION};
};

}  // namespace XOS::UI::Detail

#endif

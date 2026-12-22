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

/** @brief One view's current picture, scoped to the active GPU rather than the window preference.
 */
class VideoPresenter final {
public:

    /** @brief Replace the source picture and retire cached views only for a different frame. */
    bool SetFrame(AV::VideoFramePtr frame, bool refreshed = false);

    /** @brief Avoid exporting a GPU texture before the first paint of a raster window. */
    void SetPolicy(VideoPresentationPolicy policy, bool raster = false) noexcept {
        policy_ = policy;
        if (raster && AllowsCpu()) {
            output_ = AV::FrameOutput::RGBA;
        }
    }

    /** @brief Whether CPU pixel access and texture uploads are permitted. */
    [[nodiscard]] bool AllowsCpu() const noexcept {
        return policy_ == VideoPresentationPolicy::AUTO ||
               policy_ == VideoPresentationPolicy::COMPATIBLE;
    }

    /** @brief Choose the representation for the next worker tick. */
    [[nodiscard]] AV::FrameOutput Output() const noexcept {
        if (policy_ == VideoPresentationPolicy::DIRECT) {
            return AV::FrameOutput::DIRECT;
        }
        if (!AllowsCpu() && output_ != AV::FrameOutput::SHARED_RGBA) {
            return AV::FrameOutput::PRESENTATION;
        }
        return output_;
    }

    /** @brief Select the image for the actual canvas and report which path was used. */
    AV::Result<sk_sp<SkImage>>
    Image(SkCanvas& canvas, VideoPlaybackStatus& status, bool canRefresh = false);

    /** @brief Retain the expected picture so a late request never replaces a newer seek. */
    [[nodiscard]] AV::VideoFramePtr RefreshRequest() const noexcept {
        return refresh_ ? frame_ : nullptr;
    }

    /** @brief A busy consumer can retry directly on the next display tick. */
    [[nodiscard]] bool RetryDraw() const noexcept {
        return retry_draw_;
    }

    /** @brief Whether there is a frame to retain after a transport error. */
    [[nodiscard]] bool HasFrame() const noexcept {
        return frame_ != nullptr;
    }

private:

    VideoPresentationPolicy policy_{VideoPresentationPolicy::AUTO};
    AV::VideoFramePtr       frame_;       ///< Current decoded image.
    sk_sp<SkImage>          raster_;      ///< CPU pixels shared with Skia.
    sk_sp<SkImage>          texture_;     ///< One import or upload per picture and target context.
    sk_sp<SkImage>          previous_;    ///< Last good texture while waiting for this device.
    unsigned                attempts_{};  ///< Bounded retries across consecutive busy pictures.
    bool                    refresh_{};   ///< Re-export the retained decoder picture on the worker.
    bool                    retry_draw_{};       ///< Retry a busy consumer on the device thread.
    GrDirectContext::DirectContextID device_{};  ///< Stable identity across context replacement.
    AV::FrameOutput output_{AV::FrameOutput::PRESENTATION};      ///< Next worker preference.
    AV::FrameOutput gpu_output_{AV::FrameOutput::PRESENTATION};  ///< Remember incompatible imports.
};

}  // namespace XOS::UI::Detail

#endif

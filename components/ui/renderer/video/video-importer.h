/**
 * @file video-importer.h
 * @brief Associates a native texture importer with one actual Ganesh device.
 */

#ifndef XOS_UI_VIDEO_IMPORTER_H
#define XOS_UI_VIDEO_IMPORTER_H

#include <components/av/video/video-surface.h>
#include <components/av/video/video-decode-options.h>

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkYUVAInfo.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::UI::Detail {

/**
 * @brief Renderer-owned bridge registered for its lifetime on the drawing thread.
 * @details A cached picture can outlive the window. Imported images retain their own resources.
 */
class VideoImporter {
public:

    /**
     * @brief Associate the importer with its window context on this thread.
     * @param context Context for the current operation.
     */
    explicit VideoImporter(GrDirectContext& context) noexcept;

    /**
     * @brief Unregister before abandoning the window's rendering context.
     */
    virtual ~VideoImporter();

    /**
     * @brief Prevent copying of the video importer instance.
     */
    VideoImporter(const VideoImporter&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    VideoImporter& operator=(const VideoImporter&) = delete;

    /**
     * @brief Report whether this window can accept native surfaces.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] virtual bool Available() const noexcept {
        return true;
    }

    /**
     * @brief Request only the representation supported by this specific rendering device.
     * @return Frame format negotiated with the video decoder.
     */
    [[nodiscard]] virtual AV::FrameOutput Output() const noexcept {
        return AV::FrameOutput::PRESENTATION;
    }

    /**
     * @brief Resolve the actual destination even when multiple windows paint on one thread.
     * @param context Context for the current operation.
     * @return Matching implementation, or null if unavailable.
     */
    static VideoImporter* Find(GrDirectContext* context) noexcept;

    /**
     * @brief Start an independent attempt. Contention belongs only to this picture.
     * @param surface Native or rendering surface.
     * @param info Metadata for the current operation.
     * @return GPU image, or null to allow another import path.
     */
    sk_sp<SkImage> TryImport(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) {
        busy_ = false;
        return Import(surface, info);
    }

    /**
     * @brief A busy texture can be retried without downloading pixels.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool Busy() const noexcept {
        return busy_;
    }

    /**
     * @brief Wrap native planes, returning null when device interop is unavailable.
     * @param surface Decoder-owned surface with a retained native handle.
     * @param info Color transform, display dimensions and orientation.
     * @return GPU-backed image with an independent lifetime, or null for fallback.
     */
    virtual sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) = 0;

protected:

    /**
     * @brief Borrowed from the owning renderer.
     */
    GrDirectContext& context_;

    /**
     * @brief The pool or a producer fence was not ready during the last attempt.
     */
    bool busy_{};

private:

    /**
     * @brief Next live renderer on this UI thread.
     */
    VideoImporter* next_;
};

}  // namespace XOS::UI::Detail

#endif

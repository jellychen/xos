/**
 * @file paint-device-transform.h
 * @brief Retains the target's device transform while Skia records a tile picture.
 */

#ifndef NXR_UI_RENDERER_PAINT_DEVICE_TRANSFORM_H
#define NXR_UI_RENDERER_PAINT_DEVICE_TRANSFORM_H

#include "include/core/SkCanvas.h"

#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Supplies final device geometry for pixel-width effects recorded in logical coordinates.
 */
class PaintDeviceTransform final {
public:
    /**
     * @brief Push the destination transform for paint commands issued to this recorder.
     * @param recorder Logical picture canvas.
     * @param destination Transform that replays the picture into the physical surface.
     * @param target Live surface canvas that will replay this picture.
     */
    PaintDeviceTransform(
        const SkCanvas& recorder, SkMatrix destination, SkCanvas& target) noexcept
        : recorder_(recorder), destination_(destination), target_(target), previous_(current_) {
        current_ = this;
    }

    /**
     * @brief Restore an enclosing recording scope.
     */
    ~PaintDeviceTransform() { current_ = previous_; }

    PaintDeviceTransform(const PaintDeviceTransform&) = delete;
    PaintDeviceTransform& operator=(const PaintDeviceTransform&) = delete;

    /**
     * @brief Find whether this canvas is already recording for a tile cache.
     * @param canvas Canvas that may be a nested cache's destination.
     * @return True when the device transform is supplied by a recording scope.
     */
    [[nodiscard]] static bool IsRecording(const SkCanvas& canvas) noexcept {
        return current_ && &current_->recorder_ == &canvas;
    }

    /**
     * @brief Resolve the actual local-to-pixel matrix for ordinary or recorded commands.
     * @param canvas Active element canvas, including element and ancestor transforms.
     * @return Full device transform.
     */
    [[nodiscard]] static SkMatrix Get(const SkCanvas& canvas) noexcept {
        const auto local = canvas.getLocalToDeviceAs3x3();
        return IsRecording(canvas) ? SkMatrix::Concat(current_->destination_, local) : local;
    }

    /**
     * @brief Resolve the surface canvas from which to allocate an independent backing layer.
     * @param canvas Active element canvas, possibly recording into a tile.
     * @return Live destination during recording, or the supplied canvas during direct paint.
     */
    [[nodiscard]] static SkCanvas& GetTarget(SkCanvas& canvas) noexcept {
        return IsRecording(canvas) ? current_->target_ : canvas;
    }

private:
    /**
     * @brief Recorder associated with this scope.
     */
    const SkCanvas& recorder_;

    /**
     * @brief Actual destination transform for the logical picture.
     */
    SkMatrix destination_;

    /**
     * @brief Live surface canvas borrowed for this recording scope.
     */
    SkCanvas& target_;

    /**
     * @brief Previously active recording on this thread.
     */
    const PaintDeviceTransform* previous_;

    /**
     * @brief Current picture scope on the drawing thread.
     */
    inline static thread_local const PaintDeviceTransform* current_ = nullptr;
};

/** Shared rounding for hard rectangular edges, including pictures replayed on a device.
 *  Leave rotations and perspective to Skia. A shared edge must resolve to one pixel
 *  boundary whether drawn as a clip, background, selected row or separator.
 */
class DevicePixelGrid final {
public:
    explicit DevicePixelGrid(const SkCanvas& canvas) noexcept
        : matrix_(PaintDeviceTransform::Get(canvas)),
          aligned_(matrix_.isScaleTranslate() && std::abs(matrix_.getScaleX()) > .001f &&
                   std::abs(matrix_.getScaleY()) > .001f) {}

    [[nodiscard]] float Width() const noexcept {
        return aligned_ ? 1.f / std::abs(matrix_.getScaleX()) : 1.f;
    }
    [[nodiscard]] float Height() const noexcept {
        return aligned_ ? 1.f / std::abs(matrix_.getScaleY()) : 1.f;
    }

    [[nodiscard]] SkRect Snap(SkRect rect) const noexcept {
        if (!aligned_) return rect;
        const auto edge = [](float u, float scale, float origin) {
            // Keep the half-pixel tolerance in sync with Element::UpdateBounds.
            return (std::floor(u * scale + origin + .5001f) - origin) / scale;
        };
        return SkRect::MakeLTRB(
            edge(rect.left(), matrix_.getScaleX(), matrix_.getTranslateX()),
            edge(rect.top(), matrix_.getScaleY(), matrix_.getTranslateY()),
            edge(rect.right(), matrix_.getScaleX(), matrix_.getTranslateX()),
            edge(rect.bottom(), matrix_.getScaleY(), matrix_.getTranslateY()));
    }

    // Direct raster rectangle fills already resolve half-pixel ties upward.
    [[nodiscard]] static SkRect HardRect(SkCanvas& canvas, SkRect rect) noexcept {
        if (!canvas.recordingContext() && !PaintDeviceTransform::IsRecording(canvas)) return rect;
        return DevicePixelGrid(canvas).Snap(rect);
    }
private:
    SkMatrix matrix_;
    bool aligned_;
};

}

#endif

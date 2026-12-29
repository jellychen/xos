/**
 * @file device-pixel-grid.h
 * @brief Snap hard edges on a canvas to the final device grid.
 */

#ifndef XOS_UI_RENDERER_DEVICE_PIXEL_GRID_H
#define XOS_UI_RENDERER_DEVICE_PIXEL_GRID_H

#include "paint-device-transform.h"
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Shared rounding for hard rectangular edges, including pictures replayed on a device.
 * Leave rotations and perspective to Skia. A shared edge must resolve to one pixel
 * boundary whether drawn as a clip, background, selected row or separator.
 */
class DevicePixelGrid final {
public:

    /**
     * @brief Initialize the device pixel grid with the supplied canvas.
     * @param canvas Canvas borrowed for the drawing operation.
     */
    explicit DevicePixelGrid(const SkCanvas& canvas) noexcept
        : matrix_(PaintDeviceTransform::Get(canvas)),
          aligned_(
              matrix_.isScaleTranslate() && std::abs(matrix_.getScaleX()) > .001f &&
              std::abs(matrix_.getScaleY()) > .001f) {
    }

    /**
     * @brief Measure one device pixel along the local horizontal axis.
     * @return Size in local units, or one for a non-aligned transform.
     */
    [[nodiscard]] float Width() const noexcept {
        return aligned_ ? 1.f / std::abs(matrix_.getScaleX()) : 1.f;
    }

    /**
     * @brief Measure one device pixel along the local vertical axis.
     * @return Size in local units, or one for a non-aligned transform.
     */
    [[nodiscard]] float Height() const noexcept {
        return aligned_ ? 1.f / std::abs(matrix_.getScaleY()) : 1.f;
    }

    /**
     * @brief Align the four rectangle edges to the device grid when the transform permits.
     * @param rect Rectangle in local coordinates.
     * @return Aligned local rectangle, or the input for unsupported transforms.
     */
    [[nodiscard]] SkRect Snap(SkRect rect) const noexcept {
        if (!aligned_) {
            return rect;
        }
        const auto edge = [](float u, float scale, float origin) {
            /*
             * Keep the half-pixel tolerance in sync with Element::UpdateBounds.
             */
            return (std::floor(u * scale + origin + .5001f) - origin) / scale;
        };
        return SkRect::MakeLTRB(
            edge(rect.left(), matrix_.getScaleX(), matrix_.getTranslateX()),
            edge(rect.top(), matrix_.getScaleY(), matrix_.getTranslateY()),
            edge(rect.right(), matrix_.getScaleX(), matrix_.getTranslateX()),
            edge(rect.bottom(), matrix_.getScaleY(), matrix_.getTranslateY()));
    }

    /**
     * @brief Direct raster rectangle fills already resolve half-pixel ties upward.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param rect Rectangle in local coordinates.
     * @return Rectangle suitable for a hard-edged fill on this canvas.
     */
    [[nodiscard]] static SkRect HardRect(SkCanvas& canvas, SkRect rect) noexcept {
        if (!canvas.recordingContext() && !PaintDeviceTransform::IsRecording(canvas)) {
            return rect;
        }
        return DevicePixelGrid(canvas).Snap(rect);
    }

private:

    /**
     * @brief Effective local-to-device transform captured when the grid is constructed.
     */
    SkMatrix matrix_;

    /**
     * @brief Whether the canvas transform preserves axis-aligned pixel boundaries.
     */
    bool aligned_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_DEVICE_PIXEL_GRID_H

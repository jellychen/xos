/**
 * @file paint-device-transform.h
 * @brief Retains the target's device transform while Skia records a tile picture.
 */

#ifndef NXR_UI_RENDERER_PAINT_DEVICE_TRANSFORM_H
#define NXR_UI_RENDERER_PAINT_DEVICE_TRANSFORM_H

#include "include/core/SkCanvas.h"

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
     */
    PaintDeviceTransform(const SkCanvas& recorder, SkMatrix destination) noexcept
        : recorder_(recorder), destination_(destination), previous_(current_) {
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
     * @brief Previously active recording on this thread.
     */
    const PaintDeviceTransform* previous_;

    /**
     * @brief Current picture scope on the drawing thread.
     */
    inline static thread_local const PaintDeviceTransform* current_ = nullptr;
};

}

#endif

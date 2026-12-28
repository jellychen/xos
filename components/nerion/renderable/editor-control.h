/**
 * @file editor-control.h
 * @brief Screen-sized translation, rotation and scaling controls for scene objects.
 */

#ifndef NXR_RENDERABLE_EDITOR_CONTROL_H
#define NXR_RENDERABLE_EDITOR_CONTROL_H

#include "control-handle.h"
#include "../core/pixel-size.h"
#include "../core/vec2.h"
#include "editor-guide.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace XOS::Nerion {

class Camera;

namespace Detail {
class ControlState;
}

/**
 * @brief Common pointer ownership and undo boundaries for Transformer, Axis and Haft.
 * @details Give the control first chance at pointer down before moving the camera.
 * Release capture on PointerUp or call Cancel when focus is lost.
 */
class EditorControl : public EditorGuide {
public:

    /**
     * @brief Release any outstanding preview without invoking a user callback.
     */
    ~EditorControl() override;

    /**
     * @brief The same typed operation returned in a RayIntersection.
     */
    using Handle = ControlHandle;

    /**
     * @brief Transaction boundaries for undo history and view invalidation.
     */
    enum class Stage : std::uint8_t {
        /**
         * @brief The initial transform has been captured.
         */
        BEGIN,

        /**
         * @brief The target now contains the new local transform.
         */
        CHANGE,

        /**
         * @brief The owner released the pointer and committed the edit.
         */
        END,

        /**
         * @brief The drag stopped without committing.
         */
        CANCEL
    };

    /**
     * @brief Enable or suspend both rendering and input.
     * @param enabled False cancels capture without detaching the target.
     * @return This control.
     */
    EditorControl& SetEnabled(bool enabled);

    /**
     * @brief Change the logical handle size.
     * @param pixels Positive logical pixels for the ring radius, axis endpoint diameter or haft
     * length.
     * @return This control.
     * @throws std::invalid_argument If pixels is nonpositive or nonfinite.
     */
    EditorControl& SetSize(float pixels);

    /**
     * @brief Hit test the visible handles without a GPU readback or a scene traversal.
     * @param camera Camera of the receiving view.
     * @param viewport Logical view dimensions, excluding the window offset.
     * @param point Logical pointer position from the top left.
     * @return Topmost handle or NONE for an invalid view, hidden target or miss.
     */
    [[nodiscard]] Handle Pick(const Camera& camera, PixelSize viewport, Vec2 point) const;

    /**
     * @brief Acquire one pointer and snapshot the selected object's local transform.
     * @param camera Camera of the receiving view.
     * @param viewport Logical view dimensions.
     * @param point View-local logical pointer position.
     * @param pointerId Stable mouse, pen or touch identifier.
     * @return True when the host should capture the pointer and suspend orbit controls.
     */
    [[nodiscard]] bool
    PointerDown(const Camera& camera, PixelSize viewport, Vec2 point, std::uint64_t pointerId = 0);

    /**
     * @brief Update hover or apply an edit relative to the initial pointer sample.
     * @param camera Current camera. Keep the projection fixed during a drag.
     * @param viewport Current logical view dimensions.
     * @param point View-local logical pointer position, including positions outside during capture.
     * @param pointerId Identifier supplied to PointerDown.
     * @return True when the view needs repainting.
     */
    bool
    PointerMove(const Camera& camera, PixelSize viewport, Vec2 point, std::uint64_t pointerId = 0);

    /**
     * @brief Commit a captured gesture.
     * @param pointerId Identifier supplied to PointerDown.
     * @return True when this pointer owned the gesture.
     */
    bool PointerUp(std::uint64_t pointerId = 0);

    /**
     * @brief Restore the original local transform on Escape or capture loss.
     * @return True when a drag was cleared.
     */
    bool Cancel();

    /**
     * @brief Query the current drag operation.
     * @return NONE between gestures.
     */
    [[nodiscard]] Handle Active() const noexcept;

    /**
     * @brief Query the current hover highlight.
     * @return NONE when the pointer is clear of the control.
     */
    [[nodiscard]] Handle Hovered() const noexcept;

    /**
     * @brief Optional synchronous notification after state changes. Avoid retaining this
     * control in its own callback. The handle remains available on END and CANCEL.
     */
    std::function<void(Stage, Handle)> on_change_;

protected:

    /**
     * @brief Initialize the native gesture controller.
     * @param size Logical handle size.
     * @param external Whether the manipulated object is a separate weak selection.
     */
    explicit EditorControl(float size, bool external = false);

    /**
     * @brief Input state and the single cached geometry snapshot.
     */
    std::unique_ptr<Detail::ControlState> state_;

private:

    /**
     * @brief Share the display projection with the scene ray query.
     */
    friend class Detail::ControlState;

    /**
     * @brief Emit the display mesh for the current camera.
     * @param frame Camera and frame destination.
     * @param opacity Inherited control opacity.
     */
    void Record(const Detail::GuideFrame& frame, float opacity) const override;
};

}

#endif

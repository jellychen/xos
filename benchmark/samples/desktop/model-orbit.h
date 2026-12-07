/**
 * @file model-orbit.h
 * @brief Desktop preview input for orbiting the fitted model camera.
 */

#ifndef NXR_SAMPLES_DESKTOP_MODEL_ORBIT_H
#define NXR_SAMPLES_DESKTOP_MODEL_ORBIT_H

#include "../../../components/nerion/scene/camera/perspective.h"

#include <optional>

namespace XOS::Nerion::sample {

/**
 * @brief Map native drag and scroll input onto a fitted camera's current orbit.
 */
class ModelOrbit final {
public:

    /**
     * @brief Preserve the camera's fitted position, target and initial zoom.
     * @param camera Preview camera, which must outlive the controls.
     */
    explicit ModelOrbit(PerspectiveCamera& camera) noexcept;

    /**
     * @brief Record the mouse-down position before any movement is applied.
     * @param position Cursor in logical window coordinates.
     */
    void BeginDrag(const Vec2& position) noexcept;

    /**
     * @brief Release the active drag on mouse-up or focus loss.
     */
    void EndDrag() noexcept;

    /**
     * @brief Rotate around the original model target while the button is held.
     * @param position Current cursor in logical window coordinates.
     * @return Whether the camera moved and needs a new frame.
     */
    [[nodiscard]] bool Drag(const Vec2& position) noexcept;

    /**
     * @brief Magnify the image around the target without moving through the asset geometry.
     * @param steps Signed vertical scroll delta from the window system.
     * @return Whether the zoom changed and needs a new frame.
     */
    [[nodiscard]] bool Zoom(double steps);

private:

    /**
     * @brief Live camera and fixed world-space pivot from the initial framing.
     */
    PerspectiveCamera& camera_;
    const Vec3 target_;

    /**
     * @brief World-space radius and angles in radians around the Y-up pivot.
     */
    const float radius_;
    float azimuth_;
    float elevation_;

    /**
     * @brief Initial optical magnification and the previous cursor while dragging.
     */
    const float initial_zoom_;
    std::optional<Vec2> cursor_;
};

}  // namespace XOS::Nerion::sample
#endif

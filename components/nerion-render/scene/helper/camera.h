/**
 * @file camera.h
 * @brief Display a perspective or orthographic camera frustum in world space.
 */

#ifndef NXR_RENDER_SCENE_HELPER_CAMERA_H
#define NXR_RENDER_SCENE_HELPER_CAMERA_H

#include "../../renderable/line.h"
#include "../camera/projection.h"

namespace XOS::Nerion {

/**
 * @brief Display a perspective or orthographic camera frustum in world space.
 * @details Attach to a Scene with CreateChild<CameraHelper>().
 */
class CameraHelper final : public Line {
public:

    /**
     * @brief Observe a shared camera without prolonging its lifetime.
     * @param camera Camera to visualize, including its optional scene mount.
     * @param aspect View width divided by height for an automatic lens.
     */
    explicit CameraHelper(const std::shared_ptr<const Camera>& camera, float aspect = 1);

    /**
     * @brief Recompute all edges after lens, pose, tile or aspect changes.
     * @throws std::invalid_argument If the aspect or camera basis is invalid.
     */
    void Update();

    /**
     * @brief Replace the five colors and refresh the current frustum.
     * @param frustum Color of the near, far and connecting edges.
     * @param cone Color of the rays from the eye.
     * @param up Color of the orientation triangle.
     * @param target Color of the view axis.
     * @param cross Color of the plane crosshairs.
     * @return This helper.
     */
    CameraHelper& SetColors(Color frustum, Color cone, Color up, Color target, Color cross);

    /**
     * @brief View aspect used by Update for lenses that follow their View.
     */
    float aspect_;

private:

    /**
     * @brief Weak camera reference and default linear colors of the five guide groups.
     */
    std::weak_ptr<const Camera> camera_;
    Color                       frustum_{1, 0.40197778f, 0};
    Color                       cone_{1, 0, 0};
    Color                       up_{0, 0.40197778f, 1};
    Color                       target_{1, 1, 1};
    Color                       cross_{0.03310477f, 0.03310477f, 0.03310477f};
};

}  // namespace XOS::Nerion
#endif

/**
 * @file camera.cc
 * @brief Build camera guides from the same off-axis bounds used by rendering and picking.
 */

#include "camera.h"
#include "segments.h"
#include "../camera/axes.h"

#include <glm/geometric.hpp>

namespace XOS::Nerion {

/**
 * @brief Create a guide at the camera's current pose.
 * @param camera Weakly observed camera.
 * @param aspect Width divided by height.
 */
CameraHelper::CameraHelper(const std::shared_ptr<const Camera>& camera, float aspect)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()), aspect_(aspect), camera_(camera) {
    Update();
}

/**
 * @brief Apply a custom color scheme without changing the observed camera.
 * @param frustum Frustum edges.
 * @param cone Eye rays.
 * @param up Orientation triangle.
 * @param target Center line.
 * @param cross Plane diagonals along X and Y.
 * @return This helper.
 */
CameraHelper&
CameraHelper::SetColors(Color frustum, Color cone, Color up, Color target, Color cross) {
    frustum_ = frustum;
    cone_    = cone;
    up_      = up;
    target_  = target;
    cross_   = cross;
    Update();
    return *this;
}

/**
 * @brief Unproject the near and far rectangles, preserving lens shift and camera roll.
 */
void CameraHelper::Update() {
    Detail::Segments edges;
    const auto       camera = camera_.lock();
    if (!camera) {
        SetGeometry(edges.Build());
        return;
    }
    const auto  pose        = camera->Pose();
    const auto  eye         = Detail::HelperVector(pose.eye_);
    const auto  axes        = Detail::CameraAxes(pose);
    const auto& forward     = axes[2];
    const auto& right       = axes[0];
    const auto& up          = axes[1];
    const auto [l, r, b, t] = camera->Bounds(Detail::HelperExtent(aspect_));
    /*
     * A finite guide is necessary even for an unbounded perspective projection.
     * Parallel rays retain the near rectangle's width at every depth.
     */
    const float nearPlane = camera->NearPlane();
    const float farPlane  = camera->DepthEffectFarPlane();
    const auto  point     = [&](float x, float y, float depth) {
        const float scale = camera->IsOrthographic() ? 1 : depth / nearPlane;
        return eye + depth * forward +
               scale *
                   (std::lerp(l, r, (x + 1) * 0.5f) * right + std::lerp(b, t, (y + 1) * 0.5f) * up);
    };
    const auto corners = [&](float depth) {
        return std::array{
            point(-1, -1, depth), point(1, -1, depth), point(1, 1, depth), point(-1, 1, depth)};
    };
    const auto front = corners(nearPlane);
    const auto back  = corners(farPlane);
    /*
     * Each corresponding pair defines one connecting edge and an eye ray.
     */
    for (unsigned i = 0; i < 4; ++i) {
        const auto next = (i + 1) % 4;
        edges.Add(front[i], front[next], frustum_);
        edges.Add(back[i], back[next], frustum_);
        edges.Add(front[i], back[i], frustum_);
        edges.Add(eye, front[i], cone_);
    }
    const auto a    = point(0.7f, 1.1f, nearPlane);
    const auto bTip = point(-0.7f, 1.1f, nearPlane);
    const auto c    = point(0, 2, nearPlane);
    edges.Add(a, bTip, up_);
    edges.Add(bTip, c, up_);
    edges.Add(c, a, up_);
    edges.Add(point(0, 0, nearPlane), point(0, 0, farPlane), target_);
    edges.Add(eye, point(0, 0, nearPlane), target_);
    for (float depth : {nearPlane, farPlane}) {
        edges.Add(point(-1, 0, depth), point(1, 0, depth), cross_);
        edges.Add(point(0, -1, depth), point(0, 1, depth), cross_);
    }
    SetGeometry(edges.Build(Parent()));
}

}  // namespace XOS::Nerion

/** @file sketch-plane.h
 * @brief Shared face coordinates for snapping, previews and exact extrusion.
 */
#ifndef APP_SR3D_MODEL_SURFACE_SKETCH_PLANE_H
#define APP_SR3D_MODEL_SURFACE_SKETCH_PLANE_H
#include "operation.h"
#include <glm/glm.hpp>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {
struct SketchPlane {
    glm::dvec3              origin_, u_, v_, normal_;
    glm::dvec2              size_;
    std::vector<glm::dvec2> snaps_;

    [[nodiscard]] glm::dvec2 Local(glm::dvec3 p) const {
        return {glm::dot(p - origin_, u_), glm::dot(p - origin_, v_)};
    }

    [[nodiscard]] glm::dvec3 Local3(glm::dvec3 p) const {
        return {Local(p), glm::dot(p - origin_, normal_)};
    }

    [[nodiscard]] glm::dvec3 Point3(glm::dvec3 p) const {
        return Point(glm::dvec2(p)) + normal_ * p.z;
    }

    [[nodiscard]] glm::dvec3 Axis(int i) const {
        return {u_[i], v_[i], normal_[i]};
    }

    [[nodiscard]] glm::dvec3 Point(glm::dvec2 uv) const {
        return origin_ + u_ * uv.x + v_ * uv.y;
    }
};

inline SketchPlane FreePlane(const PlaneFrame& frame, double span = 40.) {
    return {
        frame.origin_, frame.u_, frame.v_, frame.Normal(), {span, span},
            {{0., 0.}}
    };
}

inline std::vector<glm::dvec2>
ProfileRing(SurfaceTool tool, const SurfaceProfile& p, int sides = 6) {
    std::vector<glm::dvec2> ring;
    if (tool == SurfaceTool::RECTANGLE) {
        ring = {
            {-1, -1},
            { 1, -1},
            { 1,  1},
            {-1,  1}
        };
    } else {
        int count = tool == SurfaceTool::HEXAGON ? sides : 96;
        for (int i = 0; i < count; ++i) {
            const double a = glm::radians(360. * i / count);
            ring.emplace_back(std::cos(a), std::sin(a));
        }
    }
    const auto       a = glm::radians(p.angle_);
    const glm::dvec2 dir(std::cos(a), std::sin(a));
    for (auto& xy : ring) {
        xy = glm::dvec2(p.u_, p.v_) +
             .5 * (dir * (xy.x * p.width_) + glm::dvec2(-dir.y, dir.x) * (xy.y * p.height_));
    }
    return ring;
}
}
#endif

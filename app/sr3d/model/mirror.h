/**
 * @file mirror.h
 * @brief Constrain absolute source transforms to the object's local mirror seam.
 */
#ifndef APP_SR3D_MODEL_MIRROR_H
#define APP_SR3D_MODEL_MIRROR_H

#include "topology.h"
#include <glm/mat4x4.hpp>
#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Convert the existing local weld preset to model units.
 * @param index Seam distance preset from the mirror strip.
 * @return Non-negative distance from the mirror plane in millimeters.
 */
inline float MirrorDistance(int index) {
    return std::array{0.f, .0001f, .001f, .01f, .1f}.at(index);
}

/**
 * @brief Lock seam points normal to the active plane while retaining tangential motion.
 * @param source Immutable input at pointer down.
 * @param vertices Selected control point ids.
 * @param delta Absolute local displacement, rotation or scale about the selection.
 * @param request Local mirror plane and welding distance.
 * @return Updated control cage, or null for a stale or invalid transform.
 */
inline std::shared_ptr<const Cage> MirrorTransform(
    const Cage&                    source,
    std::span<const std::uint32_t> vertices,
    const glm::mat4&               delta,
    const MeshRequest&             request) {
    const auto axis = request.axis_;
    if (axis < 0 || axis > 2 || vertices.empty()) {
        return {};
    }
    auto candidate = std::make_shared<Cage>(source);
    for (const auto id : vertices) {
        if (id >= source.points_.size()) {
            return {};
        }
        const auto& start = source.points_[id];
        auto&       point = candidate->points_[id];
        point             = glm::vec3(delta * glm::vec4(start, 1));
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            return {};
        }
        if (std::abs(start[axis]) <= request.tolerance_ ||
            std::abs(point[axis]) <= request.tolerance_ || start[axis] * point[axis] < 0) {
            point[axis] = 0;
        }
    }
    return candidate;
}

}
#endif

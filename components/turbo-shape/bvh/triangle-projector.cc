/**
 * @file triangle-projector.cc
 * @brief Builds conservative triangle bounds for closest-surface projection.
 */

#include "triangle-projector.h"

#include "base/math/nearest.h"

#include <limits>
#include <stdexcept>

namespace XOS::TS::Detail {

/**
 * @brief Initializes the triangle projector from the supplied parameters.
 * @param points Points in model coordinates.
 * @param indices Ordered index buffer.
 * @throws std::invalid_argument Expected a nonempty triangle index buffer.
 * @throws std::out_of_range Projection triangle index out of range.
 */
TriangleProjector::TriangleProjector(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices)
    : points_(points), indices_(indices) {
    if (indices.empty() || indices.size() % 3 != 0) {
        throw std::invalid_argument("Expected a nonempty triangle index buffer");
    }
    std::vector<Bounds> bounds(Count());
    for (size_t i = 0; i < indices.size(); ++i) {
        const auto id = indices[i];
        if (id >= points.size()) {
            throw std::out_of_range("Projection triangle index out of range");
        }
        const auto p = points[id];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            throw std::invalid_argument("Non-finite projection surface");
        }
        bounds[i / 3].Extend(p);
        extents_.Extend(p);
    }
    tree_.Build(bounds);
}

/**
 * @brief Computes the face result for spatial queries.
 * @param index Zero-based element index.
 * @return Computed triangle.
 */
TriangleProjector::Triangle TriangleProjector::Face(size_t index) const {
    const auto i = 3 * index;
    return {points_[indices_[i]], points_[indices_[i + 1]], points_[indices_[i + 2]]};
}

/**
 * @brief Projects a model-space point onto the target geometry.
 * @param point Point in model coordinates.
 * @param face Face to process.
 * @return Projected point in the target coordinate frame.
 */
glm::dvec3 TriangleProjector::Project(const glm::dvec3& point, size_t* face) const {
    glm::dvec3 result = point;
    double     best   = std::numeric_limits<double>::infinity();
    tree_.Search(
        best,
        [&](const Bounds& box) { return box.DistanceSquared(point); },
        [&](unsigned i) {
            const auto [a, b, c]  = Face(i);
            const auto   target   = Math::Nearest::OnTriangle(point, a, b, c);
            const double distance = Math::Nearest::Squared(point - target);
            if (distance < best) {
                best   = distance;
                result = target;
                if (face) {
                    *face = i;
                }
            }
        });
    return result;
}
}

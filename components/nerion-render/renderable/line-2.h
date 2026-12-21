/**
 * @file line-2.h
 * @brief Scene node for wide solid or dashed lines.
 */

#ifndef NXR_RENDER_RENDERABLE_LINE_2_H
#define NXR_RENDER_RENDERABLE_LINE_2_H

#include "line-material.h"
#include "../scene/geometry.h"
#include "../scene/object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Add shared wide line geometry to the scene with a per-instance LineMaterial.
 * @details Use CreateGeometry for a path or pass explicit LineSegment records to Geometry.
 * For example, set material_.width_ to 5 to draw a five-logical-pixel stroke.
 */
class Line2 final : public Object3D {
public:

    /**
     * @brief Create a wide line that retains an immutable instance buffer.
     * @param geometry Nonempty geometry constructed from LineSegment values.
     * @param material Width, color, opacity and dash controls copied into this node.
     */
    explicit Line2(std::shared_ptr<const Geometry> geometry, const LineMaterial& material = {});

    /**
     * @brief Convert colored path vertices into reusable wide-line instances.
     * @param points Consecutive local positions and optional linear colors.
     * @param topology Independent pairs, an open path, or a closed path.
     * @return Geometry ready to share between Line2 nodes.
     * @throws std::invalid_argument If the topology or source vertices are invalid.
     * @throws std::length_error If the count exceeds the signed GLES instance limit.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> CreateGeometry(
        std::span<const PointVertex> points,
        PrimitiveTopology            topology = PrimitiveTopology::LINE_STRIP);

    /**
     * @brief Borrow the geometry owner during this line's lifetime.
     * @return Shared immutable endpoint and dash-distance data.
     */
    [[nodiscard]] const std::shared_ptr<const Geometry>& GetGeometry() const noexcept {
        return geometry_;
    }

    /**
     * @brief Editable parameters copied into the next frame.
     */
    LineMaterial material_;

private:

    /**
     * @brief Per-device upload source shared across all instances.
     */
    std::shared_ptr<const Geometry> geometry_;
};

}  // namespace XOS::Nerion
#endif

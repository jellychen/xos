#pragma once
#include <glm/vec3.hpp>
#include <optional>
#include <cstddef>

namespace XOS::Sr3d::Detail {
struct BlendGrip {
    glm::vec3 axis_;
    float projection_;
    // The first signed distance locates the ball. Changing the second
    // distance alone must not move the center of the interaction ring.
    glm::vec3 Pivot(glm::vec3 picked, double signedDistance) const {
        return picked + axis_ * (projection_ * float(signedDistance));
    }
};

// Outward section bisector at a planar pair. The caller handles curved supports.
[[nodiscard]] std::optional<BlendGrip> BlendGripFrame(
    const struct SurfaceModel& source, std::size_t piece, std::size_t edge);
}

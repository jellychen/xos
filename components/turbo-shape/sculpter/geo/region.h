/**
 * @file region.h
 * @brief Projected masks with symmetry and optional occlusion testing.
 */
#ifndef TS_SCULPTER_GEO_REGION_H
#define TS_SCULPTER_GEO_REGION_H

#include "camera.h"
#include "outline.h"
#include <array>
#include <functional>
#include <cstddef>

namespace XOS::TS::Sculpter {
class Session;

/** @brief Bound lasso work by looking up edges in horizontal bands. */
class ProjectedMask {
public:

    ProjectedMask(const MaskOutline& outline, const MaskCamera& camera, int symmetry);

    [[nodiscard]] bool Valid() const {
        return shape_ != MaskShape::BRUSH;
    }

    /** @brief Occlusion is evaluated only for samples inside the projected contour. */
    using Visibility = std::function<bool(glm::dvec3)>;
    /** @brief Resolve near-plane occlusion with a frozen model-space ray query. */
    [[nodiscard]] Visibility Visible(const Session& session) const;
    [[nodiscard]] bool       Contains(glm::dvec3 local, const Visibility& visibility = {}) const;

    [[nodiscard]] const MaskCamera& Camera() const noexcept {
        return camera_;
    }

private:

    [[nodiscard]] bool   Hit(glm::dvec3 local, const Visibility& visibility) const;
    [[nodiscard]] size_t Band(double y) const;

    struct Crossing {
        double bottom_, top_, x_, slope_;
    };

    MaskShape                             shape_ = MaskShape::BRUSH;
    MaskCamera                            camera_;
    int                                   axes_ = 0;
    glm::dvec2                            min_{}, max_{};
    std::array<std::vector<Crossing>, 64> rows_;
};
}
#endif

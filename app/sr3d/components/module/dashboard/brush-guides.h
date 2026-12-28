/**
 * @file brush-guides.h
 * @brief Project the active local mirror planes into a maximum of seven secondary brush circles.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_BRUSH_GUIDES_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_BRUSH_GUIDES_H
#include <array>
#include <cmath>
#include <cstddef>
#include <glm/vec3.hpp>

namespace XOS::Sr3d::Detail {
/** @brief Fixed-storage screen coordinates and radius, ordered by mirror bit set. */
struct BrushGuides {
    std::array<glm::vec3, 7> circles_{};
    std::size_t              count_                               = 0;
    bool                     operator==(const BrushGuides&) const = default;

    /** @brief Mirror before applying the object transform. Project returns x, y and eye depth. */
    template <class Project>
    static BrushGuides
    Reflect(int axes, glm::dvec3 local, float radius, bool perspective, Project project) {
        BrushGuides result;
        const auto  primary = project(local);
        if (!(primary.z > 0) || radius <= 0) {
            return result;
        }
        for (int bits = 1; bits <= 7; ++bits) {
            if ((bits & axes) != bits) {
                continue;
            }
            auto copy = local;
            for (int i = 0; i < 3; ++i) {
                if (bits & (1 << i)) {
                    copy[i] = -copy[i];
                }
            }
            const auto p = project(copy);
            if (!(p.z > 0) || !std::isfinite(p.x) || !std::isfinite(p.y)) {
                continue;
            }
            const float r = perspective ? radius * primary.z / p.z : radius;
            if (!(r > 0) || !std::isfinite(r)) {
                continue;
            }
            const auto overlaps = [&](glm::vec3 other) {
                return std::hypot(p.x - other.x, p.y - other.y) < 1.5f;
            };
            bool duplicate = overlaps(primary);
            for (std::size_t i = 0; i < result.count_ && !duplicate; ++i) {
                duplicate = overlaps(result.circles_[i]);
            }
            if (!duplicate) {
                result.circles_[result.count_++] = {p.x, p.y, r};
            }
        }
        return result;
    }
};
}
#endif

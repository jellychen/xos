/** @file knife-input.h
 * @brief Resolve a grid or constrained knife pick against actual face trims.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_KNIFE_INPUT_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_KNIFE_INPUT_H
#include "app/sr3d/model/surface/boundary-snap.h"
#include "sketch-input.h"
#include "spline-draft.h"

namespace XOS::Sr3d::Detail {
// Keep the regular grid hit as fallback. Measure the snap radius before rounding,
// along the constrained path when the user has locked an axis or angle.
inline std::optional<glm::dvec2> KnifeBoundaryHit(
    const SurfaceModel& model, const SurfaceOperation& op, const SketchPlane& plane,
    const StrokeInput& lock, glm::dvec3 anchor, const glm::dmat4& clip,
    glm::dvec2 extent, glm::dvec2 cursor) {
    if (!op.knife_ || !lock.Valid() || !lock.values_[0].empty()) return {};
    glm::dvec3 probe;
    if (lock.axis_ >= 0) {
        auto hit = StrokeAxisHit(plane, model.origin_, clip, extent, cursor, anchor, lock.axis_, false);
        if (!hit) return {};
        probe = *hit;
    } else {
        auto hit = SketchHit(plane, model.origin_, clip, extent, cursor, false, false);
        if (!hit) return {};
        probe = glm::dvec3(*hit, 0.);
    }
    const glm::dvec2 point(lock.Target(plane, anchor, probe));
    const auto dir = lock.Locked() ? point - glm::dvec2(anchor) : glm::dvec2{};
    if (lock.Locked() && glm::length(dir) <= 1.e-6) return {};
    auto edge = BoundarySnap(model, op, point, dir);
    if (!edge || (lock.Locked() && glm::dot(*edge - glm::dvec2(anchor), dir) <= 0.)) return {};
    const auto a = clip * glm::dvec4(plane.Point(point) - model.origin_, 1.);
    const auto b = clip * glm::dvec4(plane.Point(*edge) - model.origin_, 1.);
    if (!(a.w > 0. && b.w > 0.)) return {};
    const auto delta = (glm::dvec2(a) / a.w - glm::dvec2(b) / b.w) * extent * .5;
    return glm::length(delta) < 7. ? edge : std::nullopt;
}
}
#endif

/** @file profile-pick.h
 * @brief Resolve curve and enclosed profile hits in logical screen pixels.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_PROFILE_PICK_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_PROFILE_PICK_H
#include "app/sr3d/event/surface-pick.h"
#include "app/sr3d/model/pick-view.h"
#include "app/sr3d/model/surface/model.h"
#include "sketch-input.h"

namespace XOS::Sr3d::Detail {
inline glm::vec2 ProfileScreen(glm::mat4 clip, glm::vec3 p, glm::vec2 size) {
    auto h = clip * glm::vec4(p, 1);
    if (!(h.w > 0)) {
        return glm::vec2(-1.e8f);
    }
    return (glm::vec2(h) * glm::vec2(.5f, -.5f) / h.w + .5f) * size;
}

inline SurfacePick ProjectCurve(
    const std::vector<std::vector<glm::vec3>>& curves,
    glm::mat4                                  clip,
    glm::vec2                                  size,
    glm::vec2                                  cursor,
    bool                                       snap,
    std::optional<uint32_t>                    only = {},
    const PickView*                            view = nullptr,
    float*                                     distanceOut = nullptr,
    bool                                       constrainToViewport = false) {
    SurfacePick hit;
    float       best = only && !constrainToViewport ? std::numeric_limits<float>::max() : 10.f;
    for (uint32_t i = only.value_or(0); i < curves.size() && (!only || *only == i); ++i) {
        const auto& line = curves[i];
        for (size_t j = 1; j < line.size(); ++j) {
            const auto w0 = (clip * glm::vec4(line[j - 1], 1)).w,
                       w1 = (clip * glm::vec4(line[j], 1)).w;
            if (!(w0 > 0 && w1 > 0)) {
                continue;
            }
            const auto a = ProfileScreen(clip, line[j - 1], size), d = ProfileScreen(clip, line[j], size) - a;
            const auto u =
                std::clamp(glm::dot(cursor - a, d) / std::max(1.e-9f, glm::dot(d, d)), 0.f, 1.f);
            const auto distance = glm::distance(a + u * d, cursor);
            if (distance < best) {
                // Undo perspective divide before interpolating the native spline parameter.
                double t = double(u) * w0 / ((1. - u) * w1 + double(u) * w0);
                const auto point = glm::mix(line[j - 1], line[j], float(t));
                const auto h = clip * glm::vec4(point, 1);
                if (((!only || constrainToViewport) && std::abs(h.z) > h.w) || (view && !view->Visible(point))) {
                    continue;
                }
                best           = distance;
                hit.id_        = i;
                hit.parameter_ = (j - 1 + t) / (line.size() - 1);
            }
        }
    }
    if (distanceOut) *distanceOut = best;
    if (snap && hit.parameter_) {
        const auto& line = curves[hit.id_];
        const float a    = glm::distance(cursor, ProfileScreen(clip, line.front(), size));
        const float b    = glm::distance(cursor, ProfileScreen(clip, line.back(), size));
        if (std::min(a, b) <= 8.f) {
            hit.parameter_ = a <= b ? 0. : 1.;
        }
    }
    return hit;
}

inline SurfacePick ProjectKnot(
    const std::vector<std::vector<glm::vec3>>& curves, glm::mat4 clip, glm::vec2 size,
    glm::vec2 cursor, uint32_t selected, const PickView* view = nullptr) {
    auto hit = ProjectCurve(curves, clip, size, cursor, false, selected, view, nullptr, true);
    if (!hit.parameter_ || !(*hit.parameter_ > 0. && *hit.parameter_ < 1.)) return {};
    return hit;
}

inline SurfacePick ProjectRegion(
    const SurfaceModel& model, glm::mat4 clip, glm::vec2 size, glm::vec2 cursor,
    const PickView* view, std::optional<glm::vec3>& grip) {
    SurfacePick hit;
    float front = 1.f;
    const auto regions = model.Regions();
    for (uint32_t i = 0; i < regions.size(); ++i) {
        const auto& section = regions[i];
        if (section.triangles_.empty()) continue;
        auto uv = SketchHit(section.plane_, model.origin_, clip, size, cursor, false, false);
        if (!uv || !section.Contains(*uv)) continue;
        const glm::vec3 point = section.plane_.Point(*uv) - model.origin_;
        const auto h = clip * glm::vec4(point, 1);
        if (h.w > 0 && h.z >= -h.w && h.z <= front * h.w && (!view || view->Visible(point))) {
            front = h.z / h.w;
            grip = point;
            hit.region_ = true;
            hit.id_ = i;
        }
    }
    return hit;
}

inline SurfacePick PickDrawing(
    const SurfaceModel& model, glm::mat4 clip, glm::vec2 size, glm::vec2 cursor,
    const PickView* view, bool edges, bool faces, std::optional<glm::vec3>& grip) {
    grip.reset();
    SurfacePick curve;
    float distance = 0;
    if (edges) {
        curve = ProjectCurve(model.curves_, clip, size, cursor, false, {}, view, &distance);
        if (curve.parameter_) curve.parameter_ = 0.;
    }
    // In mixed documents native vertices and edges get their usual pass
    // before region picking when no drawn curve is near the pointer.
    if (!model.pieces_.empty() && !curve.parameter_) return {};
    // Keep the full hit halo outside profiles and for edge-only selection.
    // Inside a small loop the halo must leave room for selecting its face.
    constexpr float edgeBand = 3.f;
    if (faces && (!curve.parameter_ || distance > edgeBand)) {
        auto region = ProjectRegion(model, clip, size, cursor, view, grip);
        if (region.region_) return region;
    }
    return curve;
}
}
#endif

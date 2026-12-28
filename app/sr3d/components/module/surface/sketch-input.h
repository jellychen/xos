/** @file sketch-input.h
 * @brief Invert the work plane homography in both perspective and orthographic views.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_SKETCH_INPUT_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_SKETCH_INPUT_H
#include "app/sr3d/model/surface/sketch-plane.h"
#include <span>
#include <algorithm>

namespace XOS::Sr3d::Detail {
inline std::optional<glm::dvec2> SketchHit(
    const SketchPlane& plane,
    glm::dvec3         origin,
    glm::dmat4         clip,
    glm::dvec2         size,
    glm::dvec2         cursor,
    bool               grid,
    bool               snap = true,
    double             step = 1.) {
    glm::dvec2 scale   = size * glm::dvec2(.5, -.5);
    const auto ndc     = (cursor - size * .5) / scale;
    auto       project = [&](glm::dvec4 p) {
        const auto h = clip * p;
        return glm::dvec2(h) - ndc * h.w;
    };
    const glm::dmat2 matrix(project({plane.u_, 0.}), project({plane.v_, 0.}));
    if (std::abs(glm::determinant(matrix)) < 1.e-12) {
        return {};
    }
    auto uv     = glm::inverse(matrix) * -project({plane.origin_ - origin, 1.});
    auto screen = [&](glm::dvec2 point) {
        return clip * glm::dvec4(plane.Point(point) - origin, 1.);
    };
    if (!(std::abs(uv.x) < 1.e6 && std::abs(uv.y) < 1.e6 && screen(uv).w > 0.)) {
        return {};
    }
    if (grid) {
        return glm::round(uv / step) * step;
    }
    if (!snap) {
        return uv;
    }
    double best = 7.;
    for (auto snap : plane.snaps_) {
        const auto h = screen(snap);
        if (h.w <= 0.) {
            continue;
        }
        const double distance = glm::length(scale * (glm::dvec2(h) / h.w - ndc));
        if (distance < best) {
            best = distance;
            uv   = snap;
        }
    }
    return uv;
}

// Invert the projected axis in homogeneous coordinates. A head-on axis has
// no screen direction, so upward motion uses the transverse pixel scale.
inline std::optional<glm::dvec3> StrokeAxisHit(
    const SketchPlane& plane,
    glm::dvec3         origin,
    const glm::dmat4&  clip,
    glm::dvec2         size,
    glm::dvec2         cursor,
    glm::dvec3         anchor,
    int                axis,
    bool               grid,
    double             step = 1.) {
    const auto h = clip * glm::dvec4(plane.Point3(anchor) - origin, 1.);
    if (!(h.w > 1.e-12) || axis < 0 || axis > 2) {
        return {};
    }
    const auto scale  = size * glm::dvec2(.5, -.5);
    const auto ndc    = glm::dvec2(h) / h.w;
    const auto offset = cursor - size * .5 - scale * ndc;
    auto gradient    = [&](int i) { return (glm::dvec2(clip[i]) - ndc * clip[i].w) * scale / h.w; };
    const auto   dir = gradient(axis);
    const double pixels =
        std::max({glm::length(gradient(0)), glm::length(gradient(1)), glm::length(gradient(2))});
    if (!(pixels > 1.e-12)) {
        return {};
    }
    double distance;
    if (glm::length(dir) < .02 * pixels) {
        distance = -offset.y / pixels;
    } else {
        double projected = glm::dot(offset, dir) / glm::dot(dir, dir);
        distance         = projected / (1. - projected * clip[axis].w / h.w);
    }
    if (grid) {
        distance = std::round(distance / step) * step;
    }
    const auto point = anchor + plane.Axis(axis) * distance;
    if (!(glm::length(point) <= 1.e6 && h.w + distance * clip[axis].w > 0.)) {
        return {};
    }
    return point;
}

// Rank exact point targets by distance on screen. A point on another
// workplane must not attract the cursor merely because its projection overlaps.
template <class Project, class Visible>
std::optional<glm::dvec2> SnapStroke(
    const auto&                 sections,
    const SketchPlane&          plane,
    glm::dvec2                  cursor,
    Project                     project,
    Visible                     visible,
    std::span<const glm::dvec3> junctions = {}) {
    double                    best = 8.;
    std::optional<glm::dvec2> result;
    auto                      consider = [&](glm::dvec3 p) {
        if (std::abs(glm::dot(p - plane.origin_, plane.normal_)) > 1.e-7) {
            return;
        }
        const auto uv       = plane.Local(p);
        const auto distance = glm::length(project(uv) - cursor);
        if (distance < best && visible(p)) {
            result = uv;
            best   = distance;
        }
    };
    for (auto p : junctions) {
        consider(p);
    }
    for (const auto& section : sections) {
        if (section.circle_center_) consider(*section.circle_center_);
        for (auto p : section.anchors_) {
            consider(p);
        }
    }
    return result;
}

enum class RectangleMode { CORNER, CENTER, THREE_POINT };

inline SurfaceProfile TraceProfile(
    SurfaceTool tool, glm::dvec2 start, glm::dvec2 end, bool constrain,
    RectangleMode mode = RectangleMode::CORNER, std::optional<glm::dvec2> baseEnd = {}) {
    auto d = end - start;
    if (tool == SurfaceTool::RECTANGLE) {
        if (mode == RectangleMode::THREE_POINT) {
            const auto edge = baseEnd.value_or(end) - start;
            const double width = glm::length(edge);
            if (!(width >= .001)) return {};
            const auto normal = glm::dvec2(-edge.y, edge.x) / width;
            double height = baseEnd ? glm::dot(normal, d) : 0.;
            if (constrain && baseEnd) height = std::copysign(width, height);
            const auto center = start + .5 * (edge + normal * height);
            return {center.x, center.y, width, std::abs(height),
                    glm::degrees(std::atan2(edge.y, edge.x))};
        }
        if (constrain) {
            double side = std::max(std::abs(d.x), std::abs(d.y));
            d           = {std::copysign(side, d.x), std::copysign(side, d.y)};
        }
        if (mode == RectangleMode::CENTER)
            return {start.x, start.y, 2. * std::abs(d.x), 2. * std::abs(d.y)};
        auto center = start + d * .5;
        return {center.x, center.y, std::abs(d.x), std::abs(d.y)};
    }
    double diameter = glm::length(d) * 2.;
    double angle    = 0.;
    if (tool == SurfaceTool::HEXAGON) {
        angle = glm::degrees(std::atan2(d.y, d.x));
        if (constrain) {
            angle = std::round(angle / 15.) * 15.;
        }
    } else if (constrain) {
        diameter = std::round(diameter);
    }
    return {start.x, start.y, diameter, diameter, angle};
}
}
#endif

/**
 * @file linear-sweep.cc
 * @brief Constructs side walls and shared cap edges for straight and drafted sweeps.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "linear-sweep.h"
#include "patch.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Arcs  = std::span<const std::optional<Curve>>;

/**
 * @brief Places both cap loops with opposite senses and matching through holes.
 * @param section Normalized incidence.
 * @param last First vertex at the final station.
 * @param bottom Cap facing against the travel.
 * @param top Cap facing along the travel.
 */
void Caps(const Section& section, unsigned last, auto& bottom, auto& top) {
    for (std::size_t l = 1; l < section.offsets_.size(); ++l) {
        auto&      a     = l == 1 ? bottom.outer_ : bottom.holes_.emplace_back();
        auto&      b     = l == 1 ? top.outer_ : top.holes_.emplace_back();
        const auto begin = section.offsets_[l - 1], end = section.offsets_[l];
        a.reserve(end - begin);
        b.reserve(end - begin);
        for (unsigned i = begin; i < end; ++i) {
            a.push_back(end - 1 - (i - begin));
            b.push_back(last + i);
        }
    }
}

/**
 * @brief Intersects the two inward offset lines at each corner in the sketch plane.
 * @details The sum of the normals divided by one plus their dot product has unit
 * projection on both. A tangent join has one common normal. The signed curvature
 * decides whether an arc grows or shrinks.
 * @param section Normalized contour and frame.
 * @param curves Optional rational spans.
 * @param offset Positive inward displacement.
 * @param shifts Receives per-vertex displacement vectors.
 * @param scales Receives the radius ratio of each circular span.
 * @return False on reversal, unsupported curved junctions or vanishing walls.
 */
bool Offsets(
    const Section&       section,
    Arcs                 curves,
    double               offset,
    std::vector<Point>&  shifts,
    std::vector<double>& scales) {
    const auto         n     = unsigned(section.points_.size());
    const auto&        frame = section.frame_;
    std::vector<Point> incoming(n), outgoing(n);
    shifts.resize(n);
    if (!curves.empty()) {
        scales.resize(n, 1.);
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j = section.next_[i];
        if (curves.empty() || !curves[i]) {
            const auto d = glm::normalize(section.points_[j] - section.points_[i]);
            outgoing[i] = incoming[j] = d.x * frame.dv_ - d.y * frame.du_;
            continue;
        }
        PlaneForm    circle;
        const double radius = CircularFrame(*curves[i], circle);
        if (!(radius > section.epsilon_)) {
            return false;
        }
        const auto sense =
            glm::dot(glm::cross(circle.du_, circle.dv_), section.normal_) > 0. ? 1. : -1.;
        scales[i] = 1. - sense * offset / radius;
        if (!(scales[i] * radius > section.epsilon_)) {
            return false;
        }
        const auto p = curves[i]->Controls().back();
        outgoing[i]  = -sense * circle.du_;
        incoming[j]  = -sense * glm::normalize(Point(p) / p.w - circle.origin_);
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j     = section.next_[i];
        const auto denom = 1. + glm::dot(incoming[j], outgoing[j]);
        if (!(denom > 1.e-12)) {
            return false;
        }
        if (!curves.empty() && (curves[i] || curves[j]) &&
            glm::distance(incoming[j], outgoing[j]) > 1.e-10) {
            return false;
        }
        shifts[j] = (offset / denom) * (incoming[j] + outgoing[j]);
    }
    for (unsigned i = 0; i < n; ++i) {
        if (!curves.empty() && curves[i]) {
            continue;
        }
        const auto j       = section.next_[i];
        const auto tangent = glm::cross(outgoing[i], section.normal_);
        const auto length  = glm::distance(section.points_[i], section.points_[j]);
        if (!(length + glm::dot(shifts[j] - shifts[i], tangent) > section.epsilon_)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Assembles planar walls, including the optional straight base of a draft.
 * @param section Oriented polygonal section.
 * @param points Station-major positions.
 * @param bands Number of intervals along the sweep.
 * @return Verified planar solid.
 */
Body Polyhedron(const Section& section, std::span<const Point> points, unsigned bands) {
    const auto              n = unsigned(section.points_.size());
    std::vector<PlanarFace> faces(2 + bands * n);
    Caps(section, bands * n, faces[0], faces[1]);
    for (unsigned k = 0; k < bands; ++k) {
        for (unsigned i = 0; i < n; ++i) {
            const auto a = k * n + i, b = k * n + section.next_[i];
            faces[2 + a].outer_ = {a, b, b + n, a + n};
        }
    }
    return Body::FromFaces(points, faces);
}

/**
 * @brief Shares the native lower and upper curves between each wall and its cap.
 * @param section Oriented section.
 * @param points Two vertex rings per loop in station order.
 * @param translation Cap displacement.
 * @param curves Outgoing curves or empty slots for straight segments.
 * @param scales Optional draft ratios for circular walls.
 * @return Validated, measured boundary with exact tensor walls.
 */
Body Curved(
    const Section&          section,
    std::span<const Point>  points,
    Point                   translation,
    Arcs                    curves,
    std::span<const double> scales) {
    const auto               n = unsigned(curves.size());
    std::vector<TrimmedFace> faces(2 + n);
    std::vector<CurveEdge>   edges;
    edges.reserve(2 * std::ranges::count_if(curves, [](const auto& c) { return c.has_value(); }));
    auto top = section.frame_;
    top.origin_ += translation;
    faces[0].surface_  = Surface::Plane(section.frame_);
    faces[0].reversed_ = true;
    faces[1].surface_  = Surface::Plane(top);
    Caps(section, n, faces[0], faces[1]);
    for (unsigned i = 0; i < n; ++i) {
        const auto j    = section.next_[i];
        auto&      wall = faces[2 + i];
        wall.outer_     = {i, j, j + n, i + n};
        if (!curves[i]) {
            wall.surface_ =
                Surface::Plane({points[i], points[j] - points[i], points[i + n] - points[i]});
            continue;
        }
        const auto& lower = *curves[i];
        if (scales.empty()) {
            wall.surface_ = Extrude(lower, translation);
        } else {
            std::vector<glm::dvec4> row;
            row.reserve(lower.Controls().size());
            for (const auto p : lower.Controls()) {
                const auto q = scales[i] * (Point(p) - p.w * points[i]) + p.w * points[i + n];
                row.emplace_back(q, p.w);
            }
            auto upper = Curve::Create(lower.Space(), row);
            if (!upper) {
                return {};
            }
            wall.surface_ = Ruled(lower, *upper);
        }
        if (!wall.surface_) {
            return {};
        }
        auto upper = wall.surface_.IsoCurveChecked(1, 1.);
        if (!upper) {
            return {};
        }
        edges.push_back({
            {i, j},
            lower
        });
        edges.push_back({
            {i + n, j + n},
            std::move(*upper)
        });
    }
    return Body::FromPatches(points, faces, edges);
}
}

/**
 * @brief Creates all stations before binding any edge to a face.
 * @param section Oriented loops.
 * @param translation Travel vector.
 * @param offset Inward displacement in sketch units.
 * @param foot Straight height before the taper.
 * @param curves Outgoing curves in section order.
 * @return Validated body or a failure handle.
 */
Body LinearSweep(
    const Section& section,
    const Point&   translation,
    double         offset,
    double         foot,
    Arcs           curves) {
    const auto  n     = unsigned(section.points_.size());
    const auto& frame = section.frame_;
    if (!curves.empty() && (curves.size() != n || foot > 0.)) {
        return {};
    }
    const auto          bands = foot > 0. ? 2u : 1u;
    std::vector<Point>  shifts;
    std::vector<double> scales;
    if (offset != 0. && !Offsets(section, curves, offset, shifts, scales)) {
        return {};
    }
    std::vector<Point> points((bands + 1) * n);
    for (unsigned i = 0; i < n; ++i) {
        const auto p = section.points_[i];
        points[i]    = frame.origin_ + p.x * frame.du_ + p.y * frame.dv_;
        if (bands == 2) {
            points[i + n] = points[i] + foot * section.normal_;
        }
        points[i + bands * n] = points[i] + translation;
        if (!shifts.empty()) {
            points[i + bands * n] += shifts[i];
        }
    }
    return curves.empty() ? Polyhedron(section, points, bands)
                          : Curved(section, points, translation, curves, scales);
}
}

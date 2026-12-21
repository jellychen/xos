/**
 * @file move-round.cc
 * @brief Constructs moving round tools from exact rational arcs and generators.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "motion-envelope.h"
#include "extrude.h"
#include "patch.h"
#include "revolve.h"

#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point        = glm::dvec3;
constexpr auto kPi = std::numbers::pi;

/**
 * @brief Extends the interval occupied at each radius by the axial travel.
 * @param profile Tool supports.
 * @param distance Signed travel.
 * @return Closed swept meridian.
 */
Body Axial(const RoundProfile& profile, double distance) {
    const auto&     a = *profile.outer_;
    const auto      r = a.radius_, s = a.end_radius_, d = std::abs(distance);
    const PlaneForm base{a.origin_ + std::min(distance, 0.) * a.z_, a.x_, glm::cross(a.z_, a.x_)};
    const auto      height = a.height_ + d;
    if (profile.inner_) {
        return Tube(r, profile.inner_->radius_, height, base);
    }
    if (r == s) {
        return Cylinder(r, height, base);
    }
    const std::array contour{
        glm::dvec2{0.,        0.},
        glm::dvec2{ r,        0.},
        r > s ? glm::dvec2{ r,         d}
        : glm::dvec2{ s, a.height_},
        glm::dvec2{ s,    height},
        glm::dvec2{0.,    height}
    };
    return Revolve(contour, 2. * kPi, base);
}

/**
 * @brief Extrudes four joined curves around a circular cutter with an optional residual bore.
 * @param wall Cylinder support.
 * @param pieces Two ends and two swept flanks.
 * @param hole Lens retained by a hollow cutter.
 * @return Checked extrusion.
 */
Body Slot(
    const AxialForm&                    wall,
    std::array<std::optional<Curve>, 4> pieces,
    std::array<std::optional<Curve>, 2> hole = {}) {
    std::vector<Curve> edges;
    edges.reserve(6);
    for (auto& piece : pieces) {
        if (!piece) {
            return {};
        }
        edges.push_back(std::move(*piece));
    }
    if (hole[0] || hole[1]) {
        if (!hole[0] || !hole[1]) {
            return {};
        }
        edges.push_back(std::move(*hole[0]));
        edges.push_back(std::move(*hole[1]));
    }
    return Extrude(edges, wall.height_ * wall.z_);
}

/**
 * @brief Forms a capsule with the intersection of all moving bore disks removed.
 * @param profile Complete round tool.
 * @param by Transverse displacement.
 * @return A through slot, optionally retaining a lens.
 */
Body Transverse(const RoundProfile& profile, Point by) {
    const auto& a = *profile.outer_;
    const auto  p = a.origin_, q = p + by, n = a.z_, x = glm::normalize(by), y = glm::cross(n, x);
    const auto  side = a.radius_ * y;
    std::array<std::optional<Curve>, 2> hole;
    if (profile.inner_ && glm::length(by) < 2. * profile.inner_->radius_) {
        const auto r = profile.inner_->radius_;
        const auto t = std::acos(.5 * glm::length(by) / r);
        const auto v = .5 * by + std::sin(t) * r * y;
        hole         = {Curve::Arc(p, v, n, -2. * t), Curve::Arc(q, -v, n, -2. * t)};
        if (!hole[0] || !hole[1]) {
            return {};
        }
    }
    return Slot(
        a,
        {Curve::Arc(p, side, n, kPi),
         Curve::LineChecked(p - side, q - side),
         Curve::Arc(q, -side, n, kPi),
         Curve::LineChecked(q + side, p + side)},
        std::move(hole));
}

/**
 * @brief Builds the translated half drums and the two oblique swept half rims.
 * @param wall Solid cylinder.
 * @param by Motion with positive axial component.
 * @return A capped envelope with shared generators.
 */
Body Oblique(const AxialForm& wall, Point by) {
    const auto             z = wall.z_, y = glm::normalize(glm::cross(z, by)), x = glm::cross(y, z);
    const auto             p = wall.origin_, h = wall.height_ * z;
    const auto             r = wall.radius_;
    const std::array       centres{p, p + by, p + h, p + h + by};
    std::vector<Point>     points;
    std::vector<CurveEdge> curves;
    std::vector<TrimmedFace> faces;
    points.reserve(14);
    curves.reserve(12);
    faces.reserve(12);
    for (const auto centre : centres) {
        points.push_back(centre - r * y);
        points.push_back(centre + r * y);
    }
    /*
     * A positive half rim runs from -Y to +Y. Its first strip travels
     * with the tool before joining the moved cylinder. The negative half
     * first traverses the original cylinder, then travels with the tool.
     */
    for (unsigned side = 0; side < 2; ++side) {
        const std::array rows{0u, side ? 2u : 1u, 3u};
        const auto       radial = side ? -r * x : r * x;
        for (unsigned row = 0; row < 3; ++row) {
            const auto centre = centres[rows[row]];
            const auto mid    = unsigned(points.size());
            points.push_back(centre + radial);
            const std::array ring{2 * rows[row] + side, mid, 2 * rows[row] + 1 - side};
            for (unsigned j = 0; j < 2; ++j) {
                const auto a = ring[j], b = ring[j + 1];
                auto       arc = Curve::Arc(centre, points[a] - centre, z, .5 * kPi);
                if (!arc) {
                    return {};
                }
                if (row < 2) {
                    const auto delta = 2 * (rows[row + 1] - rows[row]);
                    const auto dir   = centres[rows[row + 1]] - centre;
                    faces.push_back({
                        Extrude(*arc, dir),
                        false,
                        {a, b, b + (j ? delta : 1u), a + (j ? 1u : delta)},
                        {}
                    });
                }
                curves.push_back({
                    {a, b},
                    std::move(*arc)
                });
            }
        }
    }
    faces.push_back({
        Surface::Plane({p, x, y}
        ), true, {0, 11, 1, 8},
        {}
    });
    faces.push_back({
        Surface::Plane({centres[3], x, y}
        ), false, {6, 10, 7, 13},
        {}
    });
    faces.push_back({
        Surface::Plane({points[0], by, h}
        ), false, {0, 2, 6, 4},
        {}
    });
    faces.push_back({
        Surface::Plane({points[1], h, by}
        ), false, {1, 5, 7, 3},
        {}
    });
    return Body::FromPatches(points, faces, curves);
}
}

/**
 * @brief Selects the moving silhouette of a round tool.
 * @param profile Complete tool supports.
 * @param by Total translation.
 * @return Closed material envelope or failure.
 */
Body SlideRound(const RoundProfile& profile, Point by) {
    const auto& a         = *profile.outer_;
    const auto  axial     = glm::dot(a.z_, by);
    const auto  side      = by - axial * a.z_;
    const auto  tolerance = 1.e-14 * glm::length(by);
    if (glm::length(side) <= tolerance) {
        return Axial(profile, axial);
    }
    if (a.radius_ != a.end_radius_) {
        return {};
    }
    if (std::abs(axial) <= tolerance) {
        return Transverse(profile, side);
    }
    if (profile.inner_) {
        return {};
    }
    auto wall = a;
    if (axial < 0.) {
        wall.origin_ += by;
        by = -by;
    }
    return Oblique(wall, by);
}

/**
 * @brief Joins inner and outer circular traces with two half-circle tool ends.
 * @param profile Complete tool supports.
 * @param axis Orbit axis parallel to the tool.
 * @param angle Positive turn in radians.
 * @return A constant-depth swept slot.
 */
Body TurnRound(const RoundProfile& profile, const RotationAxis& axis, double angle) {
    const auto& a = *profile.outer_;
    const auto  n = axis.direction_, p = a.origin_;
    const auto  o = axis.origin_ + glm::dot(p - axis.origin_, n) * n;
    const auto  d = glm::distance(p, o), r = a.radius_;
    if (profile.inner_ || a.end_radius_ != r || !(d > r && angle < 2. * (kPi - std::asin(r / d)))) {
        return {};
    }
    const auto u = (p - o) / d, v = std::cos(angle) * u + std::sin(angle) * glm::cross(n, u);
    const auto q = o + d * v;
    return Slot(
        a,
        {Curve::Arc(o, (d + r) * u, n, angle),
         Curve::Arc(q, r * v, n, kPi),
         Curve::Arc(o, (d - r) * v, n, -angle),
         Curve::Arc(p, -r * u, n, kPi)});
}
}

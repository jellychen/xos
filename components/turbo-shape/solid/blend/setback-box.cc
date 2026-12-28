/**
 * @file setback-box.cc
 * @brief Stops three circular or quintic fillets at a selected vertex and closes the six-sided
 * hole.
 * @details Adapted from SMLib SmFilletVertex::CalcSetBackVert, SmFilletEdge::
 * CalcRailRailInterpolation and SmFilletCorner::CreateCornerPatch. See solid/NOTICE.
 */

#include "setback-box.h"
#include "curvature-corner.h"
#include "setback-fill.h"

#include "solid/surface/tensor.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Ring  = std::vector<unsigned>;

/**
 * @brief Interpolates the stopped rails in their common plane.
 * @details The two tangent rays meet at the pole. The equal-arm conic is circular.
 * A short arm uses the SMLib clamped Hermite fallback to avoid an ill-conditioned conic.
 * @param start First rail endpoint.
 * @param pole Intersection of the tangent rays.
 * @param end Second rail endpoint.
 * @return Unit-domain interpolant.
 */
std::optional<Curve> Join(Point start, Point pole, Point end) {
    double     a = glm::length(start - pole), b = glm::length(end - pole);
    const auto chord = glm::length(end - start);
    if (std::min(a, b) > .1 * chord) {
        const double weight = std::abs(a - b) < 1.e-6 ? std::numbers::sqrt2 * .5 : 1.;
        return Curve::FromEuclidean(
            Basis::Uniform(2).value(),
            {
                {start,     1.},
                { pole, weight},
                {  end,     1.}
        });
    }
    const auto first = glm::normalize(pole - start), last = glm::normalize(pole - end);
    a                  = std::max(a, .1 * b);
    b                  = std::max(b, .1 * a);
    const double scale = chord / (3. * (a + b));
    return Curve::FromEuclidean(
        Basis::Uniform(3).value(),
        {
            {                    start, 1.},
            {start + scale * a * first, 1.},
            {   end + scale * b * last, 1.},
            {                      end, 1.}
    });
}

/**
 * @brief Extrudes an exact rational quarter section from its setback plane.
 * @param foot Original edge at the start of the roll.
 * @param first Vector from the pole to the first contact rail.
 * @param last Vector from the pole to the second contact rail.
 * @param step Vector along the surviving part of the edge.
 * @return Unit parameter surface with the stopped section at V zero.
 */
Surface Wall(Point foot, Point first, Point last, Point step) {
    Tensor tensor{
        {Basis::Uniform(2).value(), Basis::Uniform(1).value()},
        {}
    };
    tensor.controls_.reserve(6);
    for (auto p : {foot, foot + step}) {
        tensor.controls_.emplace_back(p + first, 1.);
        tensor.controls_.push_back(glm::dvec4(p, 1.) * (.5 * std::numbers::sqrt2));
        tensor.controls_.emplace_back(p + last, 1.);
    }
    return Surface::Nurbs(std::move(tensor));
}

/**
 * @brief Maps a corner setback through the directed edge uses of SmPrimitiveCreation::CreateBox.
 * @details The upper X edges, upper left Y edge and both left Z edges have a primary
 * use opposite to their curve's natural interval. CalcSetBackVert chooses the start
 * from that use, so the corresponding distance is measured from the other end.
 * @param diagonal Directed stock diagonal starting at the selected vertex.
 * @param distance Requested travel.
 * @return Three travel distances in the local inward frame.
 */
Point Stations(Point diagonal, double distance) {
    const auto size = glm::abs(diagonal);
    const bool top = diagonal.z < 0., left = diagonal.x > 0.;
    return {
        top ? size.x - distance : distance,
        top && left ? size.y - distance : distance,
        left ? size.z - distance : distance};
}

/**
 * @brief Adds a face in outward order, including reflection of the local frame.
 * @param faces Ordered output faces.
 * @param surface Supporting geometry.
 * @param cycle Boundary in positive parameter order.
 * @param reverse Whether the support normal points inwards.
 */
void Face(std::vector<TrimmedFace>& faces, Surface surface, Ring cycle, bool reverse) {
    if (reverse) {
        std::reverse(cycle.begin(), cycle.end());
    }
    faces.push_back({std::move(surface), reverse, std::move(cycle), {}});
}

/**
 * @brief Collects the three stopped rolls and their trims before the topology check.
 */
struct CornerParts {
    std::array<Point, 23>    points_;
    std::vector<Curve>       ring_;
    std::vector<CurveEdge>   curves_;
    std::vector<TrimmedFace> faces_;
};

/**
 * @brief Fits the common hole and stages the trimmed stock faces and contact edges.
 * @param vertex Selected vertex.
 * @param diagonal Directed diagonal.
 * @param radius Contact radius of all three fillets.
 * @param distance Travel specified at that vertex.
 * @param curvature Select quintic sections instead of rational quarter circles.
 * @param parts Output for the subsequent checked topology build.
 * @return Six ordered sectors or no value if the fit fails.
 */
std::optional<std::array<Surface, 6>> FitCorner(
    Point        vertex,
    Point        diagonal,
    double       radius,
    double       distance,
    bool         curvature,
    CornerParts& parts) {
    if (!(radius > 1.e-6 && distance > radius + 1.e-6) || WorkScope::Cancelled()) {
        return {};
    }
    const auto                 stations  = Stations(diagonal, distance);
    const auto                 size      = glm::abs(diagonal);
    const auto                 sign      = glm::sign(diagonal);
    const bool                 reflected = sign.x * sign.y * sign.z < 0.;
    const std::array<Point, 3> axes{
        {{sign.x, 0., 0.}, {0., sign.y, 0.}, {0., 0., sign.z}}
    };
    auto& [points, ring, curves, faces] = parts;
    ring.reserve(6);
    curves.reserve(21);
    faces.reserve(15);

    // Keep the unmodified opposite vertex first. The flux integration frame then
    // stays away from the short knot spans and near-zero arms at the fillet.
    // IDs 1..6 are rail stops, 7..12 their intervening midpoints, 13..18 free
    // ends, 19..21 the remaining stock corners and 22 the common patch centre.
    points[0] = vertex + diagonal;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(stations[i] > radius + 1.e-6 && stations[i] < size[i] - 1.e-6 &&
              distance < size[i] - 1.e-6)) {
            return {};
        }
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        const auto step    = axes[i] * (size[i] - stations[i]);
        points[2 * i + 1]  = vertex + stations[i] * axes[i] + radius * axes[k];
        points[2 * i + 2]  = vertex + stations[i] * axes[i] + radius * axes[j];
        points[13 + 2 * i] = points[2 * i + 1] + step;
        points[14 + 2 * i] = points[2 * i + 2] + step;
        points[19 + i]     = points[0] - size[k] * axes[k];
    }

    for (unsigned i = 0; i < 3; ++i) {
        const auto j = (i + 1) % 3, k = (i + 2) % 3, b = 2 * i + 1;
        const auto start    = vertex + stations[i] * axes[i];
        const auto finish   = vertex + size[i] * axes[i];
        const auto makeWall = curvature ? CurvatureWall : Wall;
        auto       wall     = makeWall(start, radius * axes[k], radius * axes[j], finish - start);
        auto       section  = wall.IsoCurveChecked(1, 0.);
        auto       freeEnd  = wall.IsoCurveChecked(1, 1.);
        auto join = Join(points[b + 1], vertex + radius * (axes[i] + axes[j]), points[2 * j + 1]);
        if (!section || !freeEnd || !join) {
            return {};
        }
        curves.push_back({
            {12 + b, 13 + b},
            std::move(*freeEnd)
        });
        ring.push_back(std::move(*section));
        ring.push_back(std::move(*join));
        Face(faces, std::move(wall), {b, 6 + b, b + 1, 13 + b, 12 + b}, reflected);
        Face(
            faces,
            Surface::Plane({finish, axes[j], axes[k]}),
            {12 + b, 13 + b, 19 + i, 0, 19 + k},
            reflected);
        Face(
            faces,
            Surface::Plane({vertex, axes[j], axes[i]}),
            {b + 1, 7 + b, 2 * j + 1, 13 + 2 * j, 19 + i, 13 + b},
            reflected);
    }

    return SetbackFill(std::span<const Curve, 6>(ring), axes);
}
}

/**
 * @brief Evaluates the six intermediate supports without assembling a solid.
 * @param vertex Selected vertex.
 * @param diagonal Directed diagonal.
 * @param radius Contact radius of all three fillets.
 * @param distance Travel specified at that vertex.
 * @param curvature Select quintic sections instead of rational quarter circles.
 * @return Six untrimmed sectors with no topology or manifold certification.
 */
std::optional<std::array<Surface, 6>>
CornerSurfaces(Point vertex, Point diagonal, double radius, double distance, bool curvature) {
    CornerParts parts;
    return FitCorner(vertex, diagonal, radius, distance, curvature, parts);
}

/**
 * @brief Stages all curves, vertices and supports before one checked topology build.
 * @param vertex Selected vertex.
 * @param diagonal Directed diagonal.
 * @param radius Contact radius of all three fillets.
 * @param distance Travel specified at that vertex.
 * @return Native solid or an invalid body.
 */
Body SetbackBox(Point vertex, Point diagonal, double radius, double distance) {
    return SetbackBox(vertex, diagonal, radius, distance, false);
}

/**
 * @brief Stages three circular or quintic rolls and the common six-sector closure.
 * @param vertex Selected vertex.
 * @param diagonal Directed diagonal.
 * @param radius Contact radius of all three fillets.
 * @param distance Travel specified at that vertex.
 * @param curvature Select quintic sections instead of rational quarter circles.
 * @return Native solid or an invalid body.
 */
Body SetbackBox(Point vertex, Point diagonal, double radius, double distance, bool curvature) {
    CornerParts parts;
    auto        patches = FitCorner(vertex, diagonal, radius, distance, curvature, parts);
    if (!patches) {
        return {};
    }
    const auto sign                     = glm::sign(diagonal);
    const bool reflected                = sign.x * sign.y * sign.z < 0.;
    auto& [points, ring, curves, faces] = parts;
    for (unsigned i = 0; i < 6; ++i) {
        auto first = ring[i].Segment(0., .5);
        auto last  = ring[i].Segment(.5, 1.);
        auto mid   = ring[i].Point(.5);
        if (!first || !last || !mid) {
            return {};
        }
        points[7 + i] = *mid;
        curves.push_back({
            {1 + i, 7 + i},
            std::move(*first)
        });
        curves.push_back({
            {7 + i, 1 + (i + 1) % 6},
            std::move(*last)
        });
    }
    for (unsigned i = 0; i < 6; ++i) {
        auto& patch  = (*patches)[i];
        auto  radial = patch.IsoCurveChecked(0, 1.);
        if (!radial) {
            return {};
        }

        // The fitted patch may miss the original rim by its fitting tolerance.
        // The shared spoke starts at the actual split vertex of that rim.
        const auto       controls = radial->Controls();
        const glm::dvec4 split(points[7 + i], 1.);
        if (controls.front() != split) {
            std::vector<glm::dvec4> aligned(controls.begin(), controls.end());
            aligned.front() = split;
            radial          = Curve::Create(radial->Space(), aligned);
            if (!radial) {
                return {};
            }
        }

        if (!i) {
            const auto centre = radial->Point(1.);
            if (!centre) {
                return {};
            }
            points[22] = *centre;
        }
        curves.push_back({
            {7 + i, 22},
            std::move(*radial)
        });
        Face(faces, std::move(patch), {1 + i, 7 + i, 22, 7 + (i + 5) % 6}, !reflected);
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    return Body::FromPatches(points, faces, curves);
}

}

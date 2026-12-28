/**
 * @file foot-blend.cc
 * @brief Solves the straight two-plane case of a foot blend with square end caps.
 * @details C++20 adaptation of SolidCore FootBlend and BeadDefinition. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "foot-blend.h"

#include "solid/construct/sweep-order.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;

/**
 * @brief Clips a projected segment to the open interior of a rectangular support strip.
 * @param a Segment start in joint coordinates.
 * @param b Segment end in joint coordinates.
 * @param extent Strip length and leg length.
 * @return True when the segment cuts the interior.
 */
bool CutsStrip(glm::dvec2 a, glm::dvec2 b, glm::dvec2 extent) {
    double lo = 0., hi = 1.;
    for (unsigned i = 0; i < 2; ++i) {
        const double margin = 1.e-10 * std::max(1., extent[i]);
        const auto   delta  = b[i] - a[i];
        if (std::abs(delta) <= margin) {
            if (a[i] <= margin || a[i] >= extent[i] - margin) {
                return false;
            }
            continue;
        }
        auto s = (margin - a[i]) / delta, t = (extent[i] - margin - a[i]) / delta;
        if (s > t) {
            std::swap(s, t);
        }
        lo = std::max(lo, s);
        hi = std::min(hi, t);
        if (lo >= hi) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verifies that the whole straight leg strip is on its face, including across inner loops.
 * @param shell Immutable boundary.
 * @param face Incident planar face.
 * @param origin Joint start.
 * @param along Unit joint direction.
 * @param into Unit vector pointing into the face.
 * @param size Length and width of the requested strip.
 * @return True when no trim enters the strip.
 */
bool Supports(
    const Boundary& shell,
    const Face&     face,
    Point           origin,
    Point           along,
    Point           into,
    glm::dvec2      size) {
    const auto project = [&](unsigned vertex) {
        const auto p = shell.vertices_[vertex] - origin;
        return glm::dvec2(glm::dot(p, along), glm::dot(p, into));
    };
    for (unsigned i = 0; i < face.size_; ++i) {
        const auto& loop = shell.loops_[face.first_ + i];
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto& use = shell.uses_[loop.first_ + j];
            if ((shell.geometry_ && shell.geometry_->curves_[use.edge_]) ||
                CutsStrip(project(use.vertex_), project(shell.uses_[use.next_].vertex_), size)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Applies the open planar sagitta bound at the two toes.
 * @param directions Unit legs from the root.
 * @param legs Distances measured in the perpendicular plane.
 * @param sagitta Signed arc height.
 * @return True if the arc stays strictly inside both tangent limits.
 */
bool Fits(const std::array<Point, 2>& directions, std::array<double, 2> legs, double sagitta) {
    const auto wedge = std::atan2(
        glm::length(glm::cross(directions[0], directions[1])),
        glm::dot(directions[0], directions[1]));
    const auto [a, b] = legs;
    const auto s = std::sin(wedge), c = std::cos(wedge);
    const auto chord = std::sqrt(std::max(0., a * a + b * b - 2. * a * b * c));
    const auto first = std::atan2(b * s, a - b * c), second = std::atan2(a * s, b - a * c);
    const auto angle =
        sagitta < 0. ? std::min(first, second) : std::numbers::pi - std::max(first, second);
    return std::abs(sagitta) < .5 * chord * std::tan(.5 * angle);
}

/**
 * @brief Builds two equal rational quadratic spans with a shared apex on each end plane.
 * @param base Start of the joint.
 * @param run Extrusion vector.
 * @param a Offset of the first toe from the root.
 * @param b Offset of the second toe from the root.
 * @param sagitta Nonzero height at the middle of the chord.
 * @return The exact ruled arc surface, empty on ill-conditioned geometry.
 */
Surface ArcBand(Point base, Point run, Point a, Point b, double sagitta) {
    const auto chord  = b - a;
    const auto middle = a + .5 * chord;
    auto       toward = glm::normalize(glm::cross(run, chord));
    if (glm::dot(toward, middle) < 0.) {
        toward = -toward;
    }
    const auto           apex   = middle + toward * sagitta;
    const auto           ratio  = sagitta * sagitta / glm::dot(chord, chord);
    const auto           weight = 1. / std::sqrt(1. + 4. * ratio);
    const auto           shift  = (.25 + ratio) * chord;
    const std::array     row{a, apex - shift, apex, apex + shift, b};
    constexpr std::array kKnots{0., 0., 0., .5, .5, 1., 1., 1.};
    Tensor               net{
                      {*Basis::Create(2, kKnots), *Basis::Uniform(1)},
                      {}
    };
    net.controls_.reserve(10);
    for (auto end : {base, base + run}) {
        for (unsigned i = 0; i < row.size(); ++i) {
            const auto w = i % 2 ? weight : 1.;
            net.controls_.emplace_back((end + row[i]) * w, w);
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Assembles the two support strips, profile face and square planar caps.
 * @param root Start point of the joint.
 * @param run Joint vector.
 * @param a First leg vector.
 * @param b Second leg vector.
 * @param sagitta Height above the chord.
 * @return New watertight candidate with the cap arcs shared by the profile.
 */
Body Bead(Point root, Point run, Point a, Point b, double sagitta) {
    const auto                 end = root + run;
    const std::array           points{root, root + a, root + b, end, end + a, end + b};
    std::array<TrimmedFace, 5> faces;
    faces[0].outer_   = {0, 1, 4, 3};
    faces[1].outer_   = {1, 2, 5, 4};
    faces[2].outer_   = {2, 0, 3, 5};
    faces[3].outer_   = {2, 1, 0};
    faces[4].outer_   = {3, 4, 5};
    faces[0].surface_ = Surface::Plane({root, a, run});
    faces[2].surface_ = Surface::Plane({root, run, b});
    faces[3].surface_ = Surface::Plane({root, b, a});
    faces[4].surface_ = Surface::Plane({end, a, b});
    if (sagitta == 0.) {
        faces[1].surface_ = Surface::Plane({root + a, b - a, run});
        return Body::FromPatches(points, faces);
    }
    auto& band = faces[1].surface_;
    band       = ArcBand(root, run, a, b, sagitta);
    if (!band) {
        return {};
    }
    auto start  = band.IsoCurveChecked(1, 0.);
    auto finish = band.IsoCurveChecked(1, 1.);
    if (!start || !finish) {
        return {};
    }
    const std::array curves{
        CurveEdge{{1, 2},  std::move(*start)},
        CurveEdge{{4, 5}, std::move(*finish)}
    };
    return Body::FromPatches(points, faces, curves);
}

}

Body FootBlendBody(const Body& body, Point edge, std::array<double, 2> legs, double sagitta) {
    if (!body || !std::isfinite(sagitta) || !std::isfinite(glm::length(edge)) ||
        !std::ranges::all_of(legs, [](double z) { return z > 0. && std::isfinite(z); }) ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto bounds = body.Bounds();
    const auto picked = NearestEdge(body, edge);
    if (!bounds || !picked ||
        picked->distance_ > .05 * glm::length(bounds->second - bounds->first) + 1.e-3) {
        return {};
    }
    const auto& shell  = body.Shell();
    const auto  pair   = Detail::SweepOrder::Supports(body, picked->edge_);
    const auto  root   = shell.vertices_[shell.uses_[pair.x].vertex_];
    const auto  run    = shell.vertices_[shell.uses_[pair.y].vertex_] - root;
    const auto  length = glm::length(run);
    if (!(length > 0.)) {
        return {};
    }
    const auto           along = run / length;
    std::array<Point, 2> normal, into;
    for (unsigned i = 0; i < 2; ++i) {
        const auto f = shell.loops_[shell.uses_[pair[i]].loop_].face_;
        if (shell.geometry_ && !std::get_if<PlaneForm>(shell.geometry_->surfaces_[f].Form())) {
            return {};
        }
        const auto& face = shell.faces_[f];
        normal[i]        = glm::normalize(glm::cross(face.plane_.du_, face.plane_.dv_));
        into[i]          = glm::normalize(glm::cross(normal[i], i == 0 ? along : -along));
        if (!Supports(shell, face, root, along, into[i], {length, legs[i]})) {
            return {};
        }
    }
    constexpr double kZeroAngle = 1.e-4 * std::numbers::pi / 180.;
    if (!(glm::dot(normal[0], into[1]) > kZeroAngle) || !Fits(into, legs, sagitta) ||
        WorkScope::Cancelled()) {
        return {};
    }
    auto bead = Bead(root, run, legs[0] * into[0], legs[1] * into[1], sagitta);
    if (!bead || !bead.Check(CheckLevel::ALL) || WorkScope::Cancelled()) {
        return {};
    }
    return bead;
}

}

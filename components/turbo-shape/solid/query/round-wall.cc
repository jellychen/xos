/**
 * @file round-wall.cc
 * @brief Measures circular rims, conical walls and ring occupancy.
 * @details Adapted from SolidCraft kernel-solidcore topo and SMLib SmCone. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "round-wall.h"

#include "body-query.h"
#include "face-index.h"
#include "solid/boolean/boolean.h"
#include "solid/datum/cone-axis.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Chooses the common pick direction even when the native frame is reversed.
 * @param a Unit cylinder axis.
 * @return True when the axial coordinate must be negated.
 */
bool ReverseAxis(glm::dvec3 a) noexcept {
    return a.x + a.y * 1.e-3 + a.z * 1.e-6 < 0.;
}

/**
 * @brief Tests the outward surface normal against the radial direction.
 * @param shell Native shell with exact surfaces.
 * @param face Index of the wall.
 * @param axis Support frame of the wall.
 * @return True for a bore, absent for an unresolved orientation.
 */
std::optional<bool>
Inward(const Boundary& shell, std::size_t face, const AxialForm& axis) noexcept {
    const auto& surface = shell.geometry_->surfaces_[face];
    const auto& range   = surface.Domain().range_;
    if (!range[0] || !range[1]) {
        return {};
    }
    const auto jet = surface.Jet(
        std::midpoint(range[0]->x, range[0]->y), std::midpoint(range[1]->x, range[1]->y), 1);
    const auto normal = jet ? jet->Normal() : std::nullopt;
    if (!normal) {
        return {};
    }
    const auto d      = jet->point_ - axis.origin_;
    const auto radial = d - glm::dot(d, axis.z_) * axis.z_;
    return glm::dot(shell.geometry_->reversed_[face] ? -*normal : *normal, radial) < 0.;
}
}

/**
 * @brief Reads the cylinder frame and its material side before measuring trim extents.
 * @param shell Native shell.
 * @param face Wall index.
 * @param canonical Orient the axis consistently across placements.
 * @return Cylinder with its axial range still unset.
 */
std::optional<CylinderFace>
Detail::RoundWall(const Boundary& shell, std::size_t face, bool canonical) noexcept {
    if (!shell.geometry_ || face >= shell.faces_.size()) {
        return {};
    }
    const auto& surface  = shell.geometry_->surfaces_[face];
    const auto* support  = surface.CylinderSupport();
    const auto  inferred = support ? std::nullopt : SplineCylinder(surface);
    if (!support && !inferred) {
        return {};
    }

    const auto& wall   = support ? *support : *inferred;
    const auto  inward = Inward(shell, face, wall);
    if (!inward) {
        return {};
    }
    auto a = wall.z_;
    if (canonical && ReverseAxis(a)) {
        a = -a;
    }
    return CylinderFace{wall.origin_, a, wall.radius_, {}, *inward};
}

/**
 * @brief Measures a cylinder between circular rims normal to its axis.
 * @param face Native wall number.
 * @return Cylinder in its native frame or no value without two distinct rim levels.
 */
std::optional<CylinderFace> BodyQuery::CylinderBetweenRims(std::size_t face) const {
    if (!index_) {
        return {};
    }
    const auto& body = index_->body_;
    auto        wall = Detail::RoundWall(body.Shell(), face, false);
    if (!wall) {
        return {};
    }
    double low = std::numeric_limits<double>::infinity(), high = -low;
    for (const auto& use : body.FaceEdges(face)) {
        const auto rim = EdgeCircle(use.edge_);
        if (rim && std::abs(glm::dot(wall->axis_, rim->axis_)) > 1. - 1.e-9) {
            const auto along = glm::dot(rim->center_ - wall->axis_point_, wall->axis_);
            low              = std::min(low, along);
            high             = std::max(high, along);
        }
    }
    if (!(high > low)) {
        return {};
    }
    wall->range_ = {low, high};
    return wall;
}

/**
 * @brief Selects the nearest axial end center of a cylindrical face.
 * @param point World pick position.
 * @return Cylinder in canonical axis direction or no value outside pick tolerance.
 */
std::optional<CylinderFace> BodyQuery::CylinderEndAt(glm::dvec3 point) const {
    if (!index_ || !Detail::Finite(point)) {
        return {};
    }
    const auto&                 body      = index_->body_;
    const auto&                 shell     = body.Shell();
    const double                tolerance = std::max(index_->PickSize() * 1.e-3, 1.e-3);
    double                      best      = std::numeric_limits<double>::infinity();
    std::optional<CylinderFace> result;
    for (std::size_t face = 0; face < shell.faces_.size(); ++face) {
        auto wall = Detail::RoundWall(shell, face, false);
        if (!wall) {
            continue;
        }
        const auto   a      = wall->axis_;
        const auto   d      = point - wall->axis_point_;
        const double radial = glm::length(d - a * glm::dot(d, a));
        if (!(radial <= tolerance)) {
            continue;
        }
        const auto extent = body.CylinderAxialExtent(face, tolerance * 1.e-3);
        if (!extent || !extent->within_tolerance_) {
            continue;
        }
        wall->range_ = extent->range_;
        if (ReverseAxis(a)) {
            wall->axis_  = -a;
            wall->range_ = {-extent->range_.y, -extent->range_.x};
        }
        const double h = glm::dot(d, wall->axis_);
        const double score =
            radial + std::min(std::abs(h - wall->range_.x), std::abs(wall->range_.y - h));
        if (score <= tolerance && score < best) {
            result = wall;
            best   = score;
        }
    }
    return result;
}

/**
 * @brief Measures a conical wall from its apex toward the wider end.
 * @param face Native wall number.
 * @return Axis, maximum radius, limits and side paired with the half-angle in radians.
 */
std::optional<std::pair<CylinderFace, double>> BodyQuery::ConeFace(std::size_t face) const {
    if (!index_) {
        return {};
    }
    const auto& body  = index_->body_;
    const auto& shell = body.Shell();
    if (!shell.geometry_ || face >= shell.faces_.size()) {
        return {};
    }
    const auto* wall = shell.geometry_->surfaces_[face].LinearSupport();
    const auto  cone = wall ? Detail::ConeAxis(*wall) : std::nullopt;
    if (!cone || !(cone->second > 1.e-6 && cone->second < .5 * std::numbers::pi - 1.e-6)) {
        return {};
    }
    const auto& [line, half] = *cone;
    const auto& [apex, axis] = line;
    const auto inward        = Inward(shell, face, *wall);
    if (!inward) {
        return {};
    }
    const double cosine    = std::cos(half);
    const double tolerance = std::max(index_->PickSize() * 1.e-4, 1.e-3);
    double       low = std::numeric_limits<double>::infinity(), high = -low;
    const auto   note = [&](double h) {
        if (std::isfinite(h)) {
            low  = std::min(low, h);
            high = std::max(high, h);
        }
    };
    for (const auto& use : body.FaceEdges(face)) {
        note(glm::distance(shell.vertices_[use.vertex_], apex) * cosine);
        if (const auto rim = EdgeCircle(use.edge_)) {
            const auto h = glm::distance(rim->center_, apex);
            if (glm::distance(apex + axis * h, rim->center_) <= tolerance) {
                note(h);
                continue;
            }
        }
        for (int k = 0; k <= 4; ++k) {
            if (const auto p = shell.EdgePoint(use.edge_, k * .25)) {
                note(glm::distance(*p, apex) * cosine);
            }
        }
    }
    const auto radius = high * std::tan(half);
    if (!(high > 1.e-9 && radius > 1.e-9 && std::isfinite(radius))) {
        return {};
    }
    return std::pair{
        CylinderFace{apex, axis, radius, {low, high}, *inward},
        half
    };
}

/**
 * @brief Intersects the snapshot with a bounded annulus about a picked axis.
 * @param wall Axis and coordinate origin of the ring.
 * @param radii Nonnegative inner and larger outer radius.
 * @param along Increasing coordinates along the oriented axis.
 * @return Whether material intersects the ring, absent on invalid or unresolved geometry.
 */
std::optional<bool>
BodyQuery::MaterialInRing(const CylinderFace& wall, glm::dvec2 radii, glm::dvec2 along) const {
    if (!index_ ||
        !(radii.x >= 0. && radii.y > radii.x && std::isfinite(radii.y) && along.y > along.x &&
          std::isfinite(along.y - along.x)) ||
        !Detail::Finite(wall.axis_point_) || !(std::abs(glm::length(wall.axis_) - 1.) <= 1.e-12)) {
        return {};
    }
    const auto       n    = wall.axis_;
    const auto       ref  = std::abs(n.z) > .9 ? glm::dvec3(1., 0., 0.) : glm::dvec3(-n.y, n.x, 0.);
    const auto       x    = glm::normalize(ref - n * glm::dot(ref, n));
    constexpr double seam = .6131;
    const auto       u    = x * std::cos(seam) + glm::cross(n, x) * std::sin(seam);
    const PlaneForm  base{wall.axis_point_ + n * along.x, u, glm::cross(n, u)};
    const auto       height = along.y - along.x;
    const auto       ring =
        radii.x > 0. ? Tube(radii.y, radii.x, height, base) : Cylinder(radii.y, height, base);
    if (!ring) {
        return {};
    }
    const auto overlap = Boolean(index_->body_, ring, BoolOp::INTERSECT);
    return overlap ? std::optional(!overlap->empty()) : std::nullopt;
}

}

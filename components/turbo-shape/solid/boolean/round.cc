/**
 * @file round.cc
 * @brief Preserves exact conical and cylindrical walls through meridian operations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "round.h"
#include "axial.h"
#include "solid/construct/revolve.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Expresses the wall law of a full turn in common radius and height coordinates.
 * @param profile Complete round wall or tube.
 * @param axis Common origin and direction from the first operand.
 * @return Four corners of the meridian in either orientation.
 */
[[nodiscard]] Region Meridian(const RoundProfile& profile, const AxialForm& axis) {
    const auto& wall  = *profile.outer_;
    const auto  bore  = profile.inner_ ? profile.inner_->radius_ : 0.;
    const auto  first = glm::dot(wall.origin_ - axis.origin_, axis.z_);
    const auto  last  = first + std::copysign(wall.height_, glm::dot(wall.z_, axis.z_));
    return Region{
        {{bore, first}, {wall.radius_, first}, {wall.end_radius_, last}, {bore, last}},
        {},
        {}
    };
}
}

/**
 * @brief Intersects coaxial complete turns using their planar generating regions.
 * @param a First operand defining the common axis.
 * @param b Second solid on the same line, possibly in the opposite direction.
 * @param op Material rule.
 * @return Revolved components or no value when a common exact meridian cannot be proved.
 */
std::optional<std::vector<Body>> RoundBoolean(const Body& a, const Body& b, BoolOp op) {
    const auto x = ReadCompleteRoundProfile(a), y = ReadCompleteRoundProfile(b);
    if (x && !y && !x->inner_) {
        return AxialBoolean(b, a, *x->outer_, op, true);
    }
    if (y && !x && !y->inner_) {
        return AxialBoolean(a, b, *y->outer_, op, false);
    }
    if (!x || !y) {
        return std::nullopt;
    }
    const auto&  first   = *x->outer_;
    const auto&  second  = *y->outer_;
    const auto   delta   = second.origin_ - first.origin_;
    const double epsilon = 128. * std::numeric_limits<double>::epsilon();
    const double scale   = std::max({first.height_, second.height_, first.radius_, second.radius_});
    if (glm::length(glm::cross(first.z_, second.z_)) > epsilon ||
        glm::length(glm::cross(first.z_, delta)) > epsilon * scale) {
        return std::nullopt;
    }
    const auto sections = RegionBoolean(Meridian(*x, first), Meridian(*y, first), op);
    if (!sections) {
        return std::nullopt;
    }

    /*
     * A hole away from the rotation axis would generate a separate
     * internal shell. Never discard that void or return it as a solid.
     */
    const PlaneForm   base{first.origin_, first.x_, glm::cross(first.z_, first.x_)};
    std::vector<Body> result;
    result.reserve(sections->size());
    for (const auto& region : *sections) {
        if (!region.holes_.empty() ||
            !result.emplace_back(Revolve(region.outer_, 2. * std::numbers::pi, base))) {
            return std::nullopt;
        }
    }
    return result;
}

}

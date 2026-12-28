/**
 * @file end-chamfer.cc
 * @brief Turns the meridian left by the extended conical end tool.
 * @details C++20 adaptation of SolidCore rim construction. See solid/NOTICE.
 */

#include "end-chamfer.h"

#include "solid/boolean/boolean.h"
#include "solid/curve/plane-section.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Cuts the conical section of a circular shaft or bore end.
 * @param body Complete cylindrical stock or tube.
 * @param end End plane, crest and two chamfer dimensions.
 * @return Independent closed solid or an invalid handle on unsupported geometry.
 */
Body ChamferEnd(const Body& body, const EndChamfer& end) {
    const auto r = end.radius_, d = end.distance_, h = end.depth_;
    const auto length = glm::length(end.axis_);
    if (!(r > 0. && d > 0. && h > 0. && std::isfinite(r) && std::isfinite(d) && std::isfinite(h) &&
          end.wall_ >= h && length > 0. && std::isfinite(length))) {
        return {};
    }
    const auto profile = Detail::ReadRoundProfile(body);
    if (!profile || (end.bore_ && !profile->inner_)) {
        return {};
    }
    const auto&  wall  = *profile->outer_;
    const double outer = wall.radius_, inner = profile->inner_ ? profile->inner_->radius_ : 0.;
    const auto   axis = end.axis_ / length;
    if (wall.end_radius_ != outer || !(glm::length(glm::cross(axis, wall.z_)) <= 1.e-9) ||
        h >= wall.height_ || d >= outer - inner) {
        return {};
    }
    const auto bounds = body.Bounds();
    if (!bounds) {
        return {};
    }
    const auto zone =
        std::max(ZoneTolerance(), glm::length(bounds->second - bounds->first) * 1.e-9);
    const auto center =
        glm::dot(axis, wall.z_) > 0. ? wall.origin_ + wall.height_ * wall.z_ : wall.origin_;
    const auto delta = center - end.center_;
    if (!(std::abs(glm::dot(delta, axis)) <= .5 * std::min(d, h) &&
          glm::length(glm::cross(delta, axis)) <= zone &&
          std::abs(r - (end.bore_ ? inner : outer)) <= zone)) {
        return {};
    }

    /*
     * The two extended edges of the tool stay clear of the end plane and crest.
     * On a short wall, limit the extension to half the unused axial distance.
     */
    const double left   = .5 * (end.wall_ - h);
    const double margin = left > zone ? std::min(.125, left / h) : .125;
    const double sign   = end.bore_ ? 1. : -1.;
    const double offset = margin * d, up = margin * h;
    const double first = r - sign * offset, last = r + sign * (d + offset);
    if (!(first > zone && last > zone)) {
        return {};
    }
    const Region tool{
        {{first, -(h + up)}, {last, up}, {first, up}},
        {},
        {}
    };
    const Region stock{
        {{inner, -wall.height_}, {outer, -wall.height_}, {outer, 0.}, {inner, 0.}},
        {},
        {}
    };
    const auto cut = RegionBoolean(stock, tool, BoolOp::CUT);
    if (!cut || cut->size() != 1 || !cut->front().holes_.empty() ||
        cut->front().outer_.size() != 5) {
        return {};
    }
    const auto      z = glm::dot(axis, wall.z_) > 0. ? wall.z_ : -wall.z_;
    const PlaneForm frame{center, wall.x_, glm::cross(z, wall.x_)};
    auto            result = Detail::PeriodicTurn::Create(cut->front().outer_, frame);
    if (!result) {
        return {};
    }
    const double removed = body.Volume() - result.Volume();
    const double ring    = std::numbers::pi * d * h * (r + sign * d / 3.);
    if (!(removed > 0. && removed <= ring * (1. + 1.e-6) && removed >= ring * (1. - 1.e-6))) {
        return {};
    }
    return result;
}

}

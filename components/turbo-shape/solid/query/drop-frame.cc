/**
 * @file drop-frame.cc
 * @brief Selects limiting derivatives and projects the spatial tangent.
 * @details Adapted from SmDropPt::SetProperties and SmSurface::EvaluateNormal. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-frame.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tests the raw cross product before normalizing each tangent separately.
 * @param jet Sided support derivatives.
 * @return Unit normal or no value if both tests fail.
 */
std::optional<glm::dvec3> DropFrame::RegularNormal(const SurfaceJet& jet) noexcept {
    constexpr double kLimit = 1.e-8;
    auto             normal = glm::cross(jet.du_, jet.dv_);
    auto             length = glm::length(normal);
    if (length <= kLimit) {
        const auto p     = glm::abs(jet.point_);
        const auto limit = 10. * 1.e-12 * (1. + std::max({p.x, p.y, p.z}));
        const auto u = glm::length(jet.du_), v = glm::length(jet.dv_);
        if (!(u > limit && v > limit && 1. > limit)) {
            return {};
        }
        normal = glm::cross(jet.du_ / u, jet.dv_ / v);
        length = glm::length(normal);
    }
    if (!(length > kLimit && std::isfinite(length))) {
        return {};
    }
    return normal / length;
}

/**
 * @brief Retains the incoming projection when reversing a completed endpoint.
 * @param patch Support used for both limiting evaluations.
 * @param parameter Curve parameter.
 * @param uv Support coordinates.
 * @param point Spatial position.
 * @param tangent Unreversed curve tangent.
 * @param carried Whether the previous endpoint is now the start.
 * @return Regular projection state, absent on invalid or singular input.
 */
std::optional<DropFrame> DropFrame::Project(
    TensorEvaluator& patch,
    double           parameter,
    glm::dvec2       uv,
    glm::dvec3       point,
    glm::dvec3       tangent,
    bool             carried) noexcept {
    const auto& [u, v] = patch.Net().basis_;
    if (!std::isfinite(parameter) || !Finite(point) || !Finite(tangent) ||
        !(uv.x >= u.Range().x && uv.x <= u.Range().y && uv.y >= v.Range().x &&
          uv.y <= v.Range().y)) {
        return {};
    }
    const auto speed = glm::length(tangent);
    if (!(std::isfinite(speed) && speed >= 1.e-12)) {
        return {};
    }
    const auto upper = patch.NonzeroTangents(uv);
    if (!upper) {
        return {};
    }
    const auto lower = DropJet::LowerSide(*upper, tangent, carried);
    if (!lower) {
        return {};
    }

    const auto incoming = carried ? glm::bvec2(!lower->x, !lower->y) : *lower;
    const auto select   = [&](glm::bvec2 side) {
        if ((!side.x || uv.x != u.Knots()[u.Span(uv.x)]) &&
            (!side.y || uv.y != v.Knots()[v.Span(uv.y)])) {
            return upper;
        }
        return patch.NonzeroTangents(uv, side);
    };
    const auto base = select(incoming);
    if (!base) {
        return {};
    }
    const auto normal = RegularNormal(*base);
    if (!normal) {
        return {};
    }
    const auto distance = glm::dot(point - base->point_, *normal);
    const auto pair     = DropJet::OffsetTangents(distance == 0. ? *base : *upper, distance);
    if (!pair) {
        return {};
    }
    const auto rate = DropJet::Velocity((*pair)[0], (*pair)[1], carried ? -tangent : tangent);
    if (!rate) {
        return {};
    }
    const auto outgoing = carried ? select(*lower) : base;
    if (!outgoing) {
        return {};
    }
    return DropFrame{
        {parameter, uv, carried ? -*rate : *rate},
        *outgoing, base->point_, *normal, *lower
    };
}

/**
 * @brief Removes motion normal to a shared boundary only when the other axis dominates.
 * @param start First endpoint to update.
 * @param end Last endpoint to update.
 * @param low Minimum parameters.
 * @param high Maximum parameters.
 * @param tolerance Parameter tolerances.
 * @return True even when the constrained components were already zero.
 */
bool DropFrame::Align(
    DropJet&   start,
    DropJet&   end,
    glm::dvec2 low,
    glm::dvec2 high,
    glm::dvec2 tolerance) noexcept {
    const auto delta = glm::abs(end.point_ - start.point_);
    for (int i = 0; i < 2; ++i) {
        if (!(delta[1 - i] > delta[i])) {
            continue;
        }
        for (double edge : {low[i], high[i]}) {
            if (std::abs(start.point_[i] - edge) <= tolerance[i] &&
                std::abs(end.point_[i] - edge) <= tolerance[i]) {
                start.derivative_[i] = end.derivative_[i] = 0.;
                return true;
            }
        }
    }
    return false;
}

}

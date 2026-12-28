/**
 * @file drop-jet.cc
 * @brief Projects a spatial derivative onto a regular offset chart.
 * @details Adapted from SmOffsetSurface, SmSurface and SmGeomUtility. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-jet.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point              = glm::dvec3;
using Rate               = glm::dvec2;
constexpr double kZero   = 1.e-12;
constexpr double kSquare = 1.e-24;

/**
 * @brief Solves the two equations in the canonical tangent frame after a failed Gram solve.
 * @param u First tangent after small-vector normalization.
 * @param v Second tangent after small-vector normalization.
 * @param normal Oriented unit plane normal.
 * @param tangent Spatial input derivative.
 * @return Finite parameter velocities or no value for a singular projection.
 */
std::optional<Rate> PlaneRate(Point u, Point v, Point normal, Point tangent) noexcept {
    if (glm::dot(tangent, tangent) < kSquare) {
        return Rate(0.);
    }
    auto  x = u;
    Point y;
    if (!OrthogonalFrame(normal, x, y)) {
        return {};
    }
    const auto a = glm::dot(x, u), b = glm::dot(x, v), c = glm::dot(x, tangent);
    const auto d = glm::dot(y, u), e = glm::dot(y, v), f = glm::dot(y, tangent);
    const auto det = e * a - d * b;
    if (!(std::abs(det) >= kSquare)) {
        return {};
    }
    const auto second = (f * a - d * c) / det;
    double     first;
    if (std::abs(a) >= kSquare && std::abs(a) > std::abs(d)) {
        first = (c - b * second) / a;
    } else if (std::abs(d) >= kSquare) {
        first = (f - e * second) / d;
    } else {
        return {};
    }
    if (!std::isfinite(first) || !std::isfinite(second)) {
        return {};
    }
    return Rate(first, second);
}

}

/**
 * @brief Preserves the reversed endpoint comparison and the subsequent side flip.
 * @param upper Upper-interval surface tangents.
 * @param tangent Forward curve velocity.
 * @param carried True after accepting the previous span.
 * @return Per-axis lower limits or no value for a nonfinite dot product.
 */
std::optional<glm::bvec2>
DropJet::LowerSide(const SurfaceJet& upper, Point tangent, bool carried) noexcept {
    const auto direction = carried ? -tangent : tangent;
    const auto u = glm::dot(upper.du_, direction), v = glm::dot(upper.dv_, direction);
    if (!std::isfinite(u) || !std::isfinite(v)) {
        return {};
    }
    // At zero the carried endpoint chooses the opposite side from a fresh start.
    return glm::bvec2((u >= 0.) == carried, (v >= 0.) == carried);
}

/**
 * @brief Differentiates the normalized cross product once in each parameter.
 * @param base Sided first derivatives for zero distance, regular base jet otherwise.
 * @param distance Signed displacement along the support normal.
 * @return Tangent pair in U then V order or no value for an unsupported offset.
 */
std::optional<std::array<Point, 2>> DropJet::OffsetTangents(
    const SurfaceJet& base,
    double            distance) noexcept {
    const auto u = base.du_, v = base.dv_;
    if (!Finite(u) || !Finite(v) || !Finite(base.point_) || !std::isfinite(distance)) {
        return {};
    }
    if (distance == 0.) {
        return std::array{u, v};
    }
    const auto& p    = base.point_;
    const auto limit = 10. * kZero * (1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}));
    const auto cross = glm::cross(u, v);
    const auto length = glm::length(cross);
    if (glm::length(u) < limit || glm::length(v) < limit || length < limit ||
        !std::isfinite(length)) {
        return {};
    }

    const auto normal = cross / length;
    const auto adjust = [&](Point direction, Point derivative) {
        const auto change = (derivative - glm::dot(normal, derivative) * normal) / length;
        return direction + distance * change;
    };
    const auto du = adjust(u, glm::cross(base.duu_, v) + glm::cross(u, base.duv_));
    const auto dv = adjust(v, glm::cross(base.duv_, v) + glm::cross(u, base.dvv_));
    if (!Finite(du) || !Finite(dv)) {
        return {};
    }
    return std::array{du, dv};
}

/**
 * @brief Applies the single-vector branch of the surface tangent projection.
 * @param du Offset U tangent.
 * @param dv Offset V tangent.
 * @param tangent Spatial velocity.
 * @return Parameter velocity, zero at a collapsed direction, or no value on failure.
 */
std::optional<Rate> DropJet::Velocity(Point du, Point dv, Point tangent) noexcept {
    if (!Finite(du) || !Finite(dv) || !Finite(tangent)) {
        return {};
    }
    const auto a = glm::dot(du, du), c = glm::dot(dv, dv);
    if (a < kSquare || c < kSquare) {
        return Rate(0.);
    }

    // Only the normal check and fallback use normalized short directions.
    auto u = du, v = dv;
    if ((a < kZero && !Unitize(u)) || (c < kZero && !Unitize(v))) {
        return {};
    }
    auto normal = glm::cross(u, v);
    if (!Unitize(normal)) {
        return {};
    }
    const auto b = glm::dot(du, dv), det = a * c - b * b;
    const auto d = glm::dot(du, tangent), e = glm::dot(dv, tangent);
    const Rate numerator{d * c - e * b, a * e - b * d};
    if (det == 0. || std::abs(det) < std::abs(numerator.x) * kZero ||
        std::abs(det) < std::abs(numerator.y) * kZero) {
        return PlaneRate(u, v, normal, tangent);
    }
    const auto rate = numerator / det;
    if (!std::isfinite(det) || !std::isfinite(rate.x) || !std::isfinite(rate.y)) {
        return {};
    }
    return rate;
}

}

/**
 * @file planarity.cc
 * @brief Implements the unpadded control-box path of SmSurface::IsPlanar.
 * @details Adapted from SmBSplineSurface and SmPseudoBox. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planarity.h"
#include "box-frame.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <glm/common.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Verifies the complete positive-weight hull against the midpoint tangent plane.
 * @param surface Native tensor surface with a bounded UV domain.
 * @return Midpoint chart, absent on degeneracy, invalid weights or a bowed control net.
 */
std::optional<PlaneForm> PlanarTensor(const Surface& surface) noexcept {
    const auto* net = surface.ControlNet();
    if (!net) {
        return {};
    }
    const auto u = net->basis_[0].Range(), v = net->basis_[1].Range();
    const auto mid = surface.Jet((u.x + u.y) * .5, (v.x + v.y) * .5, 1);
    if (!mid) {
        return {};
    }

    /*
     * Follow PlanarTensor::of's normalization cutoff independently of the
     * SMLib recognition tolerances. The anchor keeps translations out of scale.
     */
    const double a = glm::length(mid->du_), b = glm::length(mid->dv_);
    if (!(a > 1.e-9 && b > 1.e-9 && std::isfinite(a) && std::isfinite(b))) {
        return {};
    }
    const auto   x      = mid->du_ / a;
    auto         normal = glm::cross(x, mid->dv_ / b);
    const double length = glm::length(normal);
    if (!(length > 1.e-9 && std::isfinite(length))) {
        return {};
    }
    normal /= length;
    const auto& first = net->controls_.front();
    if (!(first.w > 0.)) {
        return {};
    }
    const auto anchor = glm::dvec3(first) / first.w;
    double     scale = 0., distance = std::abs(glm::dot(mid->point_ - anchor, normal));
    for (const auto& h : net->controls_) {
        if (!(h.w > 0.)) {
            return {};
        }
        const auto delta = glm::dvec3(h) / h.w - anchor;
        if (!Detail::Finite(delta)) {
            return {};
        }
        scale    = std::max(scale, glm::length(delta));
        distance = std::max(distance, std::abs(glm::dot(delta, normal)));
    }
    if (!std::isfinite(scale) ||
        !(distance <= 64. * std::numeric_limits<double>::epsilon() * scale)) {
        return {};
    }
    return PlaneForm{mid->point_, x, glm::cross(normal, x)};
}

/**
 * @brief Projects all homogeneous controls directly into the corner-derived frame.
 * @param surface Native untrimmed support.
 * @param tolerance Maximum deviation with a special scale-aware default.
 * @return Reference decision and frame or no value on invalid geometry or overflow.
 */
std::optional<Planarity> SurfacePlanarity(const Surface& surface, double tolerance) {
    if (!surface || !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        const auto normal = SurfaceJet{plane->origin_, plane->du_, plane->dv_}.Normal();
        if (!normal) {
            return {};
        }
        return Planarity{plane->origin_, *normal, 0., true, true};
    }

    /*
     * Existing tensors are borrowed. Only a procedural support needs an owned
     * conversion, retained until the last control has been visited.
     */
    Surface     converted;
    const auto* net = surface.ControlNet();
    if (!net) {
        converted = surface.ToNurbs();
        net       = converted.ControlNet();
        if (!net) {
            return {};
        }
    }
    const auto& controls = net->controls_;
    const auto  width    = net->basis_[0].Count();
    const auto  pole     = [](glm::dvec4 h) { return glm::dvec3(h) / h.w; };
    if (controls.front().w == 0. || controls[width - 1].w == 0. ||
        controls[controls.size() - width].w == 0. || controls.back().w == 0.) {
        return {};
    }
    const auto a = pole(controls.front()), b = pole(controls[width - 1]);
    const auto c = pole(controls[controls.size() - width]), d = pole(controls.back());
    const auto axes       = Detail::Box::MakeFrame((a - b) + (c - d), (a - c) + (b - d));
    const auto& [x, y, z] = axes;
    using Detail::Box::Determinant;
    const double det = Determinant(x, y, z);
    if (!(std::abs(det) >= 1.e-12)) {
        return {};
    }

    /*
     * Accumulate extrema in storage order without materializing a Cartesian
     * copy of the control net. Each coordinate uses the original determinant.
     */
    glm::dvec3 low(std::numeric_limits<double>::max()), high = -low;
    for (const auto& h : controls) {
        if (h.w == 0.) {
            return {};
        }
        const auto       p = pole(h);
        const glm::dvec3 q{
            Determinant(p, y, z) / det, Determinant(x, p, z) / det, Determinant(x, y, p) / det};
        if (!Detail::Finite(q)) {
            return {};
        }
        low  = glm::min(low, q);
        high = glm::max(high, q);
    }
    const auto length = high - low;
    const auto half   = .5 * length;
    const auto mid    = low + half;
    const auto point  = x * mid.x + y * mid.y + z * mid.z;
    if (!Detail::Finite(point) || !Detail::Finite(length)) {
        return {};
    }
    if (tolerance == 1.e-12) {
        tolerance *= 1. + std::max({length.x, length.y, length.z});
    }
    const auto deviation = std::min({half.x, half.y, half.z});
    const bool regular   = half.z < tolerance && half.x >= tolerance && half.y >= tolerance;
    return Planarity{point, glm::cross(x, y), deviation, deviation < tolerance, regular};
}

}

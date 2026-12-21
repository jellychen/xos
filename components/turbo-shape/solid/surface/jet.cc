/**
 * @file jet.cc
 * @brief Computes differential invariants with singularity checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "jet.h"

#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid {

/**
 * @brief Normalizes tangents before crossing where their scales would overflow.
 * @return A unit normal at a regular point.
 */
std::optional<glm::dvec3> SurfaceJet::Normal() const noexcept {
    const auto scale = [](const glm::dvec3& v) {
        return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    };
    const double u = scale(du_), v = scale(dv_);
    if (!(u > 0. && v > 0.)) {
        return {};
    }
    const auto   a = du_ / u, b = dv_ / v, n = glm::cross(a, b);
    const double area = glm::dot(n, n);
    if (!(area > 1.e-20 * glm::dot(a, a) * glm::dot(b, b))) {
        return {};
    }
    return n / std::sqrt(area);
}

/**
 * @brief Converts two world directions to the tangent basis before contracting the Hessian.
 * @param a First tangent vector.
 * @param b Second tangent vector.
 * @return Normal component of the second derivative or failure at singular points.
 */
std::optional<double> SurfaceJet::Curvature(const glm::dvec3& a, const glm::dvec3& b)
    const noexcept {
    const double e = glm::dot(du_, du_), f = glm::dot(du_, dv_), g = glm::dot(dv_, dv_);
    const double determinant = e * g - f * f;
    const auto   n           = Normal();
    if (!n || !(determinant > 1.e-16 * e * g) || !std::isfinite(determinant)) {
        return {};
    }
    const auto components = [&](const glm::dvec3& v) {
        const double u = glm::dot(v, du_), w = glm::dot(v, dv_);
        return glm::dvec2{u * g - w * f, w * e - u * f} / determinant;
    };
    const auto   x = components(a), y = components(b);
    const double k =
        glm::dot(*n, duu_ * (x.x * y.x) + duv_ * (x.x * y.y + x.y * y.x) + dvv_ * (x.y * y.y));
    if (!std::isfinite(k)) {
        return {};
    }
    return k;
}

}

/**
 * @file recognition.cc
 * @brief Reconstructs the SMLib circle frame, sweep and edge tangent on native splines.
 * @details C++20 adaptation of SmCircle, SmCurve, SmGeomUtility and SmVector3d. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "recognition.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Takes the largest coordinate magnitude for the scaled zero test.
 * @param v Vector in model units.
 * @return Absolute coordinate maximum.
 */
double Magnitude(glm::dvec3 v) noexcept {
    return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
}

/**
 * @brief Uses the same component order as the reference inner product.
 * @param a First vector.
 * @param b Second vector.
 * @return Unscaled inner product.
 */
double Dot(glm::dvec3 a, glm::dvec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/**
 * @brief Evaluates length without changing the sum of squares.
 * @param v Cartesian vector.
 * @return Euclidean length.
 */
double Length(glm::dvec3 v) noexcept {
    return std::sqrt(Dot(v, v));
}

/**
 * @brief Applies the three-point planar circumcenter test with the first point at the origin.
 * @param b Second projected sample.
 * @param c Third projected sample.
 * @return Circle center or no value for a nearly collinear or ill-conditioned triple.
 */
std::optional<glm::dvec2> Center(glm::dvec2 b, glm::dvec2 c) noexcept {
    const double tol = 1.e-6 * (1. + std::max(std::abs(c.x), std::abs(c.y)));
    const double bb = glm::dot(b, b), cc = glm::dot(c, c);
    if (bb < tol * tol || glm::dot(b - c, b - c) < tol * tol || cc < tol * tol) {
        return {};
    }
    const auto offset = (glm::dot(b, c) / cc) * c - b;
    if (std::sqrt(glm::dot(offset, offset)) < 2.e-12 * cc) {
        return {};
    }
    const auto   u = 2. * (glm::dvec2(0.) - b), v = 2. * (b - c);
    const double det = u.x * v.y - v.x * u.y;
    const double x   = (0. - bb) * v.y - (bb - cc) * u.y;
    const double y   = u.x * (bb - cc) - v.x * (0. - bb);
    if (det == 0. || std::abs(det) < std::abs(x) * 1.e-12 || std::abs(det) < std::abs(y) * 1.e-12) {
        return {};
    }
    return glm::dvec2{x / det, y / det};
}

/**
 * @brief Reproduces CCWAngleBetween including the near-parallel sine branch.
 * @param x Initial radial direction.
 * @param last Last radial vector.
 * @param axis Oriented unit normal.
 * @return Increasing arc angle in degrees.
 */
double Sweep(glm::dvec3 x, glm::dvec3 last, glm::dvec3 axis) noexcept {
    const auto   a  = glm::cross(glm::cross(axis, x), axis);
    const auto   b  = glm::cross(glm::cross(axis, last), axis);
    const double aa = Dot(a, a), bb = Dot(b, b);
    double       degrees = 0.;
    if (aa >= 100. * 1.e-24 && bb >= 100. * 1.e-24) {
        const auto   normal = glm::cross(a, b);
        const double dot = Dot(a, b), cosine = dot * dot / aa / bb;
        double       angle;
        if (cosine < .81) {
            angle = std::acos((dot < 0. ? -1. : 1.) * std::sqrt(cosine));
        } else {
            const auto acute = std::asin(std::sqrt(Dot(normal, normal) / aa / bb));
            angle            = dot < 0. ? std::numbers::pi - acute : acute;
        }
        degrees = (Dot(normal, axis) < 0. ? -angle : angle) * 180. / std::numbers::pi;
    }
    if (std::abs(degrees) < 1.e-6) {
        degrees = 360.;
    } else if (degrees < 0.) {
        degrees += 360.;
    }
    return degrees;
}

}

/**
 * @brief Identifies candidate circle parameters while leaving the original spline unchanged.
 * @param curve Native homogeneous spline.
 * @param scale Multiplier of the SMLib analytic tolerance.
 * @return Analytic circle data or no value for unsupported or rejected candidates.
 */
std::optional<SpatialArc> RecognizeCircle(const Curve& curve, double scale) noexcept {
    if (curve.Space().Degree() != 2 || !curve.Space().IsClamped() ||
        !(scale >= 0. && std::isfinite(scale))) {
        return {};
    }
    const auto range  = curve.Space().Range();
    const auto sample = [&](double f) { return curve.Point(range.x + f * (range.y - range.x)); };
    const auto middle = sample(.4567);
    if (!middle) {
        return {};
    }
    const double tolerance = scale * 100. * 1.e-12 * (1. + Magnitude(*middle));
    double       degrees;
    return Detail::CircleAtTolerance(curve, tolerance, degrees);
}

/**
 * @brief Fits the reference three samples and verifies the remaining circle samples.
 * @param curve Native homogeneous spline.
 * @param tolerance Absolute distance threshold.
 * @param degrees Recovered sweep before the radian conversion.
 * @return Oriented circle parameters or no value for failed recognition.
 */
std::optional<SpatialArc>
Detail::CircleAtTolerance(const Curve& curve, double tolerance, double& degrees) noexcept {
    if (curve.Space().Degree() != 2 || !curve.Space().IsClamped() || !(tolerance >= 0.) ||
        !std::isfinite(tolerance)) {
        return {};
    }

    const auto range  = curve.Space().Range();
    const auto sample = [&](double f) { return curve.Point(range.x + f * (range.y - range.x)); };

    /*
     * Test the Euclidean control box before evaluating the three candidate samples.
     */
    glm::dvec3 low{}, high{};
    bool       initial = true;
    for (const auto& h : curve.Controls()) {
        if (!(h.w > 0.)) {
            return {};
        }
        const auto p = glm::dvec3(h) / h.w;
        if (!Detail::Finite(p)) {
            return {};
        }
        low     = initial ? p : glm::min(low, p);
        high    = initial ? p : glm::max(high, p);
        initial = false;
    }
    const auto zero = 1.e-12 * (1. + std::max(Magnitude(low), Magnitude(high)));
    if (Magnitude(high - low) <= std::max(tolerance, zero)) {
        return {};
    }
    const auto a = curve.Point(range.x), b = sample(.45), c = sample(.90);
    if (!a || !b || !c) {
        return {};
    }
    const auto ab = *b - *a, ac = *c - *a;
    glm::dvec3 x = ab, y = ac, z;
    if (!Detail::OrthogonalFrame(x, y, z)) {
        return {};
    }
    const auto uv = Center({Dot(x, ab), Dot(y, ab)}, {Dot(x, ac), Dot(y, ac)});
    if (!uv) {
        return {};
    }
    const auto   center = *a + uv->x * x + uv->y * y;
    const double radius = Length(center - *a);
    if (!(radius > 0. && radius <= (Length(ab) + Length(*c - *b)) / 1.e-6)) {
        return {};
    }

    /*
     * Compare each sample to the first radius before averaging. Use the literal
     * upper endpoint for the last evaluation to preserve its exact control value.
     */
    double     sum = radius;
    glm::dvec3 end;
    for (unsigned i = 1; i < 5; ++i) {
        const auto p = i == 4 ? curve.Point(range.y) : sample(double(i) / 4.);
        if (!p) {
            return {};
        }
        end                 = *p - center;
        const double length = Length(end);
        if (std::abs(length - radius) > tolerance || std::abs(Dot(end, z)) > tolerance) {
            return {};
        }
        sum += length;
    }
    x = *a - center;
    y = *b - center;
    if (!Detail::OrthogonalFrame(x, y, z)) {
        return {};
    }
    degrees          = Sweep(x, end, z);
    const auto angle = degrees * (std::numbers::pi / 180.);
    auto       axis  = glm::cross(x, y);
    if (!Detail::Unitize(axis) || !std::isfinite(angle) || !std::isfinite(sum)) {
        return {};
    }
    return SpatialArc{center, axis, x, sum / 5., 0., angle};
}

/**
 * @brief Uses the same evaluation flag as SmApiEdgeTangent and normalizes its derivative.
 * @param curve Retained spline.
 * @param t Edge parameter.
 * @return Unit direction, absent for invalid parameters or vanishing derivatives.
 */
std::optional<glm::dvec3> EdgeTangent(const Curve& curve, double t) noexcept {
    const auto interval = curve.Space().Range();
    if (!(t >= interval.x && t <= interval.y)) {
        return {};
    }

    /*
     * SmBSplineCurve maps the API's TRUE flag to NL_LEFT, which uses the span
     * starting at a repeated knot. Jet calls the preceding span the left limit.
     */
    const auto jet = curve.Jet(t, 1, false);
    if (!jet) {
        return {};
    }
    auto tangent = (*jet)[1];
    if (!Detail::Unitize(tangent)) {
        return {};
    }
    return tangent;
}

}

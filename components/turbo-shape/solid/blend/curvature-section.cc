/**
 * @file curvature-section.cc
 * @brief Solves the endpoint derivative law for a curvature-continuous planar fillet.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "curvature-section.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {

/**
 * @brief Solves the equal-control-spacing quadratic of FairBlendCurveDerivatives.
 * @param chord Vector between contacts.
 * @param opposed Negative sum of the two unit endpoint tangents.
 * @return Distance from a cubic endpoint to its adjacent control point, or zero.
 */
double Handle(glm::dvec3 chord, glm::dvec3 opposed) {
    constexpr double kZero = 1.e-12;
    const double     a     = glm::dot(opposed, opposed) - 1.;
    const double     b     = 2. * glm::dot(chord, opposed);
    const double     c     = glm::dot(chord, chord);
    if (std::abs(a) < kZero) {
        return std::abs(b) < kZero ? 0. : -c / b;
    }
    if (c < kZero) {
        return 0.;
    }
    const double p = b / (2. * a);
    const double d = p * p - c / a;
    if (std::abs(d) < kZero || (d < 0. && d > -1.e-6)) {
        return -p;
    }
    if (!(d > 0.)) {
        return 0.;
    }
    const double root    = std::sqrt(d);
    const double smaller = -root - p;
    return smaller < 0. ? root - p : smaller;
}
}

/**
 * @brief Solves the NVIDIA fair derivative length and interpolates a planar quintic.
 * @param first First rolling contact.
 * @param second Second rolling contact.
 * @param corner Intersection of the two endpoint tangents.
 * @return Homogeneous controls or no value on a degenerate section.
 */
std::optional<std::array<glm::dvec4, 6>>
FairQuintic(glm::dvec3 first, glm::dvec3 second, glm::dvec3 corner) {
    const auto start = corner - first;
    const auto end   = second - corner;
    const auto a = glm::length(start), b = glm::length(end);
    if (!(a > 0. && b > 0.)) {
        return {};
    }
    const auto   u = start / a, v = end / b;
    const double speed = 3. * Handle(second - first, -v - u);
    if (!(speed > 0. && speed < 2.5 * std::min(a, b))) {
        return {};
    }

    /*
     * The second derivatives of both plane supports vanish. In the quintic
     * Hermite interpolant this makes the first and last three controls
     * equally spaced. The inner controls stay short of the tangent crossing.
     */
    const auto t0 = u * speed / 5., t1 = v * speed / 5.;
    return std::array<glm::dvec4, 6>{
        {{first, 1.},
         {first + t0, 1.},
         {first + 2. * t0, 1.},
         {second - 2. * t1, 1.},
         {second - t1, 1.},
         {second, 1.}}
    };
}
}

}

/**
 * @file cubic.cc
 * @brief Recognizes trimmed cubic profiles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "cubic.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using UV           = glm::dvec2;
using Coefficients = std::array<double, 4>;

/**
 * @brief Evaluates the symmetric multiaffine form of a cubic.
 * @param points Original polygon.
 * @param s First parameter.
 * @param t Second parameter.
 * @param u Last parameter.
 * @return Blossom value.
 */
UV Blossom(PlanarCubic points, double s, double t, double u) noexcept {
    std::size_t count = 4;
    for (double fraction : {s, t, u}) {
        --count;
        for (std::size_t i = 0; i < count; ++i) {
            points[i] += (points[i + 1] - points[i]) * fraction;
        }
    }
    return points[0];
}

/**
 * @brief Finds the only sign change in a cubic Bernstein interval.
 * @param coeff Control values.
 * @return Root fraction.
 */
double Bisect(const Coefficients& coeff) noexcept {
    double low = 0., high = 1.;
    for (unsigned i = 0; i < 64; ++i) {
        const double mid = .5 * (low + high);
        if (mid == low || mid == high) {
            break;
        }
        auto net = coeff;
        for (int count = 3; count > 0; --count) {
            for (int j = 0; j < count; ++j) {
                net[j] = net[j] * (1. - mid) + net[j + 1] * mid;
            }
        }
        if ((net[0] > 0.) == (coeff[0] > 0.)) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return .5 * (low + high);
}

/**
 * @brief Searches candidate parameters by Bernstein sign variations.
 * @param c Local control coefficients.
 * @param low Parameter lower bound.
 * @param high Parameter upper bound.
 * @param depth Remaining subdivisions.
 * @param work Shared work budget.
 * @param accept Full planar verification.
 * @return Whether any candidate was accepted.
 */
template <class Predicate>
bool Search(
    const Coefficients& c,
    double              low,
    double              high,
    unsigned            depth,
    unsigned&           work,
    const Predicate&    accept) noexcept {
    unsigned changes  = 0;
    double   previous = 0.;
    for (double v : c) {
        if (v != 0.) {
            changes += previous != 0. && (previous > 0.) != (v > 0.);
            previous = v;
        }
    }
    if (!changes) {
        return false;
    }
    if (changes == 1 && c[0] != 0. && c[3] != 0.) {
        return accept(low + (high - low) * Bisect(c));
    }
    if (!depth || !work) {
        return accept(low) || accept(high);
    }
    --work;
    const double a = .5 * (c[0] + c[1]), b = .5 * (c[1] + c[2]), d = .5 * (c[2] + c[3]);
    const double x = .5 * (a + b), y = .5 * (b + d), z = .5 * (x + y);
    const double mid = .5 * (low + high);
    return Search({c[0], a, x, z}, low, mid, depth - 1, work, accept) || (z == 0. && accept(mid)) ||
           Search({z, y, d, c[3]}, mid, high, depth - 1, work, accept);
}

/**
 * @brief Chooses the more sensitive endpoint coordinate and tests its roots.
 * @param curve Source polygon.
 * @param point Candidate endpoint.
 * @param direction Local tangent or hull diagonal.
 * @param accept Verification callback.
 * @return Whether a parameter matches.
 */
template <class Predicate>
bool FindEnd(const PlanarCubic& curve, UV point, UV direction, const Predicate& accept) noexcept {
    if (accept(0.) || accept(1.)) {
        return true;
    }
    const int    axis = std::abs(direction.x) >= std::abs(direction.y) ? 0 : 1;
    Coefficients c;
    for (unsigned i = 0; i < 4; ++i) {
        c[i] = curve[i][axis] - point[axis];
    }
    unsigned work = 128;
    return Search(c, 0., 1., 48, work, accept);
}

}

/**
 * @brief Tests a cubic restriction in either direction by all four blossom controls.
 * @param source Original sketch cubic.
 * @param piece Candidate restriction.
 * @return False for noncubic segments or an unconfirmed restriction.
 */
bool CubicContains(const SketchSegment& source, const SketchSegment& piece) noexcept {
    const auto* full = std::get_if<PlanarCubic>(&source);
    const auto* part = std::get_if<PlanarCubic>(&piece);
    if (!full || !part) {
        return false;
    }
    auto low = full->front(), high = low;
    for (auto p : *full) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    const double scale = std::max({1., glm::length(low), glm::length(high)});
    const double tol   = std::min(1.e-9, 128. * std::numeric_limits<double>::epsilon() * scale);
    const auto& [a, b, c, d] = *part;
    for (auto p : {a, d}) {
        if (glm::any(glm::lessThan(p, low - tol)) || glm::any(glm::greaterThan(p, high + tol))) {
            return false;
        }
    }
    return FindEnd(*full, a, a == b ? high - low : b - a, [&](double u) {
        return glm::distance(Blossom(*full, u, u, u), a) <= tol &&
               FindEnd(*full, d, c == d ? high - low : d - c, [&](double v) {
                   return u != v && glm::distance(Blossom(*full, v, v, v), d) <= tol &&
                          glm::distance(Blossom(*full, u, u, v), b) <= tol &&
                          glm::distance(Blossom(*full, u, v, v), c) <= tol;
               });
    });
}

}

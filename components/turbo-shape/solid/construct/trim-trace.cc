/**
 * @file trim-trace.cc
 * @brief Samples natural curve intervals by the trimming bisection rules.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "trim-trace.h"
#include "solid/affine/orthogonal.h"

#include <algorithm>
#include <numbers>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;
using Jet   = std::array<Point, 5>;

/**
 * @brief Step decision after distance and angular tests.
 */
enum class Step {
    /**
     * @brief The interval is too long.
     */
    CUT,
    /**
     * @brief Keep the current interval.
     */
    ACCEPT,
    /**
     * @brief Try twice the current width.
     */
    GROW
};

/**
 * @brief Tests the chord and endpoint tangent rotation without a height criterion.
 * @param a Start sample.
 * @param b Trial sample.
 * @param limit Squared maximum chord length.
 * @return Bisection decision.
 */
Step Test(const Jet& a, const Jet& b, double limit) {
    bool keep = false;
    if (limit > 1.e-12) {
        const auto delta  = b[0] - a[0];
        const auto length = glm::dot(delta, delta);
        if (length > limit) {
            return Step::CUT;
        }
        keep = length >= limit / 4.;
    }
    auto u = a[1], v = b[1];
    if (!Unitize(u) || !Unitize(v)) {
        return Step::ACCEPT;
    }
    const auto angle = std::acos(std::clamp(glm::dot(u, v), -1., 1.)) * 180. / std::numbers::pi;
    if (angle > 15.) {
        return Step::CUT;
    }
    return angle < 7.5 && !keep ? Step::GROW : Step::ACCEPT;
}

/**
 * @brief Tests quarter samples on the clipped knot intervals before accepting a step.
 * @param curve Input curve.
 * @param a Starting jet.
 * @param start First parameter.
 * @param end Trial parameter.
 * @param limit Squared maximum chord length.
 * @return True when no interior sample requests a cut.
 */
bool Interior(const Curve& curve, const Jet& a, double start, double end, double limit) {
    const auto knots = curve.Space().Knots();
    auto       it    = std::lower_bound(knots.begin(), knots.end(), start - 1.e-12);
    const auto stop  = std::upper_bound(it, knots.end(), end + 1.e-12);
    const auto check = [&](double low, double high) {
        for (double t : {.25, .5, .75}) {
            const auto p = curve.Jet(low + t * (high - low), 1);
            if (!p || (glm::dot((*p)[1], (*p)[1]) >= 1.e-24 && Test(a, *p, limit) == Step::CUT)) {
                return false;
            }
        }
        return true;
    };
    if (stop - it < 2) {
        return check(start, end);
    }
    if (*it - start > 1.e-6 && !check(start, *it)) {
        return false;
    }
    for (; it + 1 != stop; ++it) {
        if (!check(*it, *(it + 1))) {
            return false;
        }
    }
    return end - *it <= 1.e-6 || check(*it, end);
}
}

/**
 * @brief Tessellates a trimming edge at fifteen degrees and half its five-chord length.
 * @param curve Spatial spline in the natural interval.
 * @param points Destination in native direction including both endpoints.
 * @return True for a complete trace.
 */
bool TraceTrim(const Curve& curve, std::vector<Point>& points) {
    points.clear();
    const auto r     = curve.Space().Range();
    const auto width = r.y - r.x;
    auto       jet   = curve.Jet(r.x, 1);
    if (!jet || !(width > 1.e-12)) {
        return false;
    }
    if (glm::dot((*jet)[1], (*jet)[1]) < 1.e-24) {
        const auto sample = curve.Jet(r.x + .001 * width, 1);
        if (!sample) {
            return false;
        }
        (*jet)[1] = glm::dot((*sample)[1], (*sample)[1]) < 1.e-24 ? Point(1.) : (*sample)[1];
    }
    points.push_back((*jet)[0]);
    double length   = 0.;
    auto   previous = points.front();
    for (unsigned i = 1; i <= 5; ++i) {
        const auto p = curve.Point(i == 5 ? r.y : r.x + double(i) / 5. * width);
        if (!p) {
            return false;
        }
        length += glm::distance(previous, *p);
        previous = *p;
    }
    const auto   limit   = (length / 2.) * (length / 2.);
    const double minimum = width / 100000.;
    const double zero    = 1.e-12 * (1. + std::max(std::abs(r.x), std::abs(r.y)));
    double       start = r.x, step = width;
    while (start < r.y) {
        double last = 0.;
        for (unsigned trial = 0;; ++trial) {
            const auto remaining = r.y - start;
            if (trial > 100 || points.size() > 100001 || !(start + step > start)) {
                return false;
            }
            if (step > remaining || (start + step < r.y - zero && start + 2. * step > r.y + zero)) {
                step = remaining;
            }
            const auto end  = step == remaining ? r.y : start + step;
            auto       next = curve.Jet(end, 1);
            if (!next) {
                return false;
            }
            if (glm::dot((*next)[1], (*next)[1]) < 1.e-24) {
                const auto sample = curve.Jet(start + .99 * step, 1);
                if (!sample) {
                    return false;
                }
                (*next)[1] =
                    glm::dot((*sample)[1], (*sample)[1]) < 1.e-24 ? (*jet)[1] : (*sample)[1];
            }
            auto decision = Test(*jet, *next, limit);
            if (decision != Step::CUT && !Interior(curve, *jet, start, end, limit)) {
                decision = Step::CUT;
            }
            if (decision == Step::GROW && points.size() == 1 && step == width &&
                glm::distance((*jet)[0], (*next)[0]) < 1.e-12) {
                decision = Step::CUT;
            }
            if (decision == Step::CUT && step > minimum) {
                if (last == 0.) {
                    step = std::max(minimum, .5 * step);
                    continue;
                }
                step = last;
                next = curve.Jet(start + step, 1);
                if (!next) {
                    return false;
                }
            } else if (decision == Step::GROW && end < r.y - zero) {
                last = step;
                step = std::min(remaining, 2. * step);
                continue;
            }
            points.push_back((*next)[0]);
            jet   = next;
            start = step == remaining ? r.y : start + step;
            step  = std::min(step, r.y - start);
            break;
        }
    }
    return points.size() > 1;
}
}

}

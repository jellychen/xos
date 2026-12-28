/**
 * @file variable-extend.h
 * @brief Builds a precise G1 extension of an open linear fillet spine.
 * @details Adapted from NVIDIA SMLib NL_CrvAdv.cpp and NL_Geom.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_EXTEND_H
#define TS_SOLID_BLEND_VARIABLE_EXTEND_H

#include "solid/curve/curve.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Rebuilds a nonrational degree-one spine from its original control polygon.
 * @param original Unextended clamped open curve.
 * @param target Requested new endpoint outside the original domain.
 * @return Extended curve or no value for unsupported or singular data.
 */
[[nodiscard]] inline std::optional<Curve> ExtendVariableSpine(
    const Curve& original,
    double       target) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto& space  = original.Space();
    const auto  domain = space.Range();
    const auto  points = original.Controls();
    if (space.Degree() != 1 || !space.IsClamped() || !std::isfinite(target) ||
        (target >= domain.x && target <= domain.y) || points.front() == points.back() ||
        std::ranges::any_of(points, [](const auto& point) { return point.w != 1.; })) {
        return {};
    }

    /*
     * N_CrvEvalUnboundedPtsAndDerivs grows the active span by at most 90% per
     * step. Count the spans first so neither end requires repeated reallocations.
     */
    const bool   first   = target < domain.x;
    const double fixed   = first ? domain.y : domain.x;
    const double start   = first ? domain.x : domain.y;
    const auto   advance = [=](double end) {
        const double limit = .9 * std::abs(fixed - end);
        if (std::abs(target - end) <= limit) {
            return target;
        }
        return first ? end - limit : end + limit;
    };
    const auto  source = space.Knots();
    std::size_t count  = 0;
    for (double end = start; end != target;) {
        const double next = advance(end);
        if (next == end || !std::isfinite(next) || ++count > Basis::MaxKnots() - source.size()) {
            return {};
        }
        end = next;
    }

    std::vector<double>     knots(source.size() + count);
    std::vector<glm::dvec4> poles(points.size() + count);
    const auto              offset = first ? count : 0;
    std::copy(source.begin(), source.end(), knots.begin() + offset);
    std::copy(points.begin(), points.end(), poles.begin() + offset);

    /*
     * The G1 branch of N_CrvExtendByParamDist normalizes before rescaling.
     * Cancelling these factors changes the subsequent Newton iterates.
     */
    double end   = start;
    double width = first ? start - source[2] : start - source[points.size() - 1];
    for (std::size_t i = 0; i < count; ++i) {
        const auto index  = first ? count - i : points.size() + i - 1;
        const auto anchor = glm::dvec3(poles[index]);
        glm::dvec3 direction;
        double     magnitude = 0.;
        for (std::size_t step = 1; step <= 2 && step < points.size() + i; ++step) {
            direction = anchor - glm::dvec3(poles[first ? index + step : index - step]);
            magnitude = std::sqrt(glm::dot(direction, direction));
            if (magnitude != 0.) {
                break;
            }
        }
        if (!(magnitude > 0.) || !std::isfinite(magnitude) || width == 0.) {
            return {};
        }
        const double next     = advance(end);
        const double distance = magnitude * ((next - end) / width);
        direction *= 1. / magnitude;
        const auto dest = first ? index - 1 : index + 1;
        poles[dest]     = glm::dvec4(anchor + distance * direction, 1.);
        const auto knot = first ? dest : dest + 1;
        knots[knot] = knots[knot + 1] = next;
        width                         = next - end;
        end                           = next;
    }

    auto basis = Basis::Adopt(1, std::move(knots));
    if (!basis) {
        return {};
    }
    return Curve::Adopt(std::move(*basis), std::move(poles));
}

}

#endif

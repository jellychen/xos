/**
 * @file radius-jet.h
 * @brief Evaluates only the scalar ordinate of a homogeneous radius profile.
 * @details Adapted from sm_CrvRationalBasisDerivs and sm_CrvDerivs. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RADIUS_JET_H
#define TS_SOLID_BLEND_RADIUS_JET_H

#include "solid/curve/curve.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

#include <type_traits>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Evaluates a mapped radius and its first two derivatives in native reduction order.
 * @param profile Homogeneous scalar law, possibly extended.
 * @param t Parameter in the current law domain.
 * @param scale Edge interval length divided by law map length.
 * @param reversed Whether traversal is opposite the law orientation.
 * @return Rescaled radius jet, absent on unsupported degree or singular data.
 */
[[nodiscard]] inline std::optional<glm::dvec3>
RadiusJet(const Curve& profile, double t, double scale, bool reversed) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (!std::isfinite(t) || !(scale > 0.) || !std::isfinite(scale)) {
        return {};
    }
    const auto& space  = profile.Space();
    const auto  span   = space.Span(t);
    const auto  reduce = [&]<int Degree>() -> std::optional<glm::dvec3> {
        std::array<std::array<double, 17>, 3> rows;
        if (!FillKnotRows<true, true>(
                space.Knots(), std::integral_constant<int, Degree>{}, span, t, rows)) {
            return {};
        }
        const auto* poles = profile.Controls().data() + span - Degree;
        glm::dvec3  weights(0.);
        for (int i = 0; i <= Degree; ++i) {
            weights += poles[i].w * glm::dvec3(rows[0][i], rows[1][i], rows[2][i]);
        }
        if (!CanDivide(weights.x)) {
            return {};
        }

        glm::dvec3 result(0.);
        for (int i = 0; i <= Degree; ++i) {
            const double w = poles[i].w;
            if (w == 0.) {
                return {};
            }
            const double value = w * rows[0][i] / weights.x;
            const double slope = (w * rows[1][i] - weights.y * value) / weights.x;
            const double second =
                (w * rows[2][i] - 2. * weights.y * slope - weights.z * value) / weights.x;
            result += glm::dvec3(value, slope, second) * (poles[i].x * (1. / w));
        }
        result.y /= scale;
        if (reversed) {
            result.y = -result.y;
        }
        result.z /= scale * scale;
        if (!Finite(result)) {
            return {};
        }
        return result;
    };
    switch (space.Degree()) {
    case 1:  return reduce.template operator()<1>();
    case 2:  return reduce.template operator()<2>();
    case 3:  return reduce.template operator()<3>();
    default: return {};
    }
}

}

#endif

/**
 * @file domain.cc
 * @brief Clamps open coordinates and preserves periodic endpoints during wrapping.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "domain.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {

/**
 * @brief Enforces finite stops without preventing periodic Newton steps.
 * @param uv Input parameters.
 * @return Clamped coordinates.
 */
glm::dvec2 ParameterDomain::Clamp(glm::dvec2 uv) const noexcept {
    for (int d = 0; d < 2; ++d) {
        if (range_[d] && !period_[d]) {
            uv[d] = std::clamp(uv[d], range_[d]->x, range_[d]->y);
        }
    }
    return uv;
}

/**
 * @brief Keeps a one-ulp seam overshoot on its original side.
 * @param uv Requested coordinates.
 * @return Equivalent positions in periodic intervals.
 */
glm::dvec2 ParameterDomain::Wrap(glm::dvec2 uv) const noexcept {
    for (int d = 0; d < 2; ++d) {
        if (!period_[d] || !range_[d]) {
            continue;
        }
        const auto r = *range_[d];
        double&    x = uv[d];
        if (x >= r.x && x <= r.y) {
            continue;
        }
        const double slack = 1.e-12 * std::max({period_[d], std::abs(r.x), std::abs(r.y)});
        if (x > r.y && x - r.y <= slack) {
            x = r.y;
        } else if (x < r.x && r.x - x <= slack) {
            x = r.x;
        } else {
            x = std::clamp(x - std::floor((x - r.x) / period_[d]) * period_[d], r.x, r.y);
        }
    }
    return uv;
}

}

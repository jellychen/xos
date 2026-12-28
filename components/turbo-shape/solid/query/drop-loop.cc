/**
 * @file drop-loop.cc
 * @brief Orders trims for integration without closing real spatial gaps.
 * @details Adapted from SmFace::CreateOrientedTrimBoundary. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-loop.h"

#include "drop-pole.h"
#include "face-quadrature.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Adds a missing parameter side only when all its controls collapse to one point.
 * @param support Surface containing the projected curves.
 * @param uses Ordered uses, with the final endpoint preceding the first start.
 * @return Owned and oriented UV curves or no value for a nonclosing loop.
 */
std::optional<std::vector<Curve>> DropLoop::Orient(
    const Surface&            support,
    std::span<const DropLoop> uses) {
    const auto* net = support.ControlNet();
    if (!net || uses.empty() || !uses.back().trim_) {
        return {};
    }
    const auto& last     = *uses.back().trim_;
    auto        previous = last.Point(last.Space().Range()[uses.back().reversed_ ? 0 : 1]);
    if (!previous) {
        return {};
    }
    std::vector<Curve> loop;
    loop.reserve(uses.size() + 1);
    for (const auto& use : uses) {
        if (!use.trim_) {
            return {};
        }
        auto trim = use.reversed_ ? use.trim_->ReversedChecked() : std::optional<Curve>(*use.trim_);
        if (!trim) {
            return {};
        }
        const auto range = trim->Space().Range();
        const auto start = trim->Point(range.x);
        if (!start || start->z != 0. || previous->z != 0.) {
            return {};
        }
        const auto gap   = *start - *previous;
        const auto scale = 1.e-12 * (1. + std::max(std::abs(start->x), std::abs(start->y)));
        if (glm::dot(gap, gap) > scale) {
            const int  fixed  = gap.x == 0. ? 0 : 1;
            const auto bounds = net->basis_[1 - fixed].Range();
            if (gap[fixed] != 0. || !DropPole::Collapsed(*net, fixed, (*start)[fixed]) ||
                (*previous)[1 - fixed] < bounds.x || (*previous)[1 - fixed] > bounds.y ||
                (*start)[1 - fixed] < bounds.x || (*start)[1 - fixed] > bounds.y) {
                return {};
            }
            auto side = Curve::LineChecked(*previous, *start);
            if (!side) {
                return {};
            }
            loop.push_back(std::move(*side));
        } else if (!SameAbscissa(previous->x, start->x) || !SameAbscissa(previous->y, start->y)) {
            return {};
        }
        previous = trim->Point(range.y);
        if (!previous) {
            return {};
        }
        loop.push_back(std::move(*trim));
    }
    return loop;
}

}

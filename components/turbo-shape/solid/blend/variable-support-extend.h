/**
 * @file variable-support-extend.h
 * @brief Extends nonperiodic plane supports for variable-radius fillet solves.
 * @details Adapted from SmOffsetSurface and N_SrfEvalPtDerivsUnbounded. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_SUPPORT_EXTEND_H
#define TS_SOLID_BLEND_VARIABLE_SUPPORT_EXTEND_H

#include "variable-support.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Advances a planar G1 ruled extension, leaving the previous domain intact on failure.
 * @param chart Original analytic frame and any earlier extension.
 * @param q Requested parameter pair before domain enlargement.
 * @return True when the resulting domain contains the requested parameters.
 */
[[nodiscard]] inline bool ExtendSupport(PlanarSupport& chart, glm::dvec2 q) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const bool active = chart.extendedHigh_.x > chart.extendedLow_.x &&
                        chart.extendedHigh_.y > chart.extendedLow_.y;
    auto       lo     = active ? chart.extendedLow_ : chart.low_;
    auto       hi     = active ? chart.extendedHigh_ : chart.high_;
    if (!(hi.x > lo.x && hi.y > lo.y && std::isfinite(q.x) && std::isfinite(q.y))) {
        return false;
    }
    if (q.x >= lo.x && q.x <= hi.x && q.y >= lo.y && q.y <= hi.y) {
        return true;
    }

    /* The native unbounded evaluator rejects a large padded target before modifying either axis. */
    auto target = q;
    for (int d = 0; d < 2; ++d) {
        if (q[d] < lo[d]) {
            target[d] -= hi[d] - lo[d];
        } else if (q[d] > hi[d]) {
            target[d] += hi[d] - lo[d];
        }
    }
    if (std::abs(target.x) > 1.e12 || std::abs(target.y) > 1.e12) {
        target = q;
        if (std::abs(q.x) > 1.e12 || std::abs(q.y) > 1.e12) {
            return false;
        }
    }

    auto poles = chart.poles_;
    if (!active) {
        for (unsigned i = 0; i < 4; ++i) {
            const double u = i & 2 ? hi.x : lo.x, v = i & 1 ? hi.y : lo.y;
            poles[i] =
                chart.origin_ + u * chart.x_ * chart.scale_.x + v * chart.y_ * chart.scale_.y;
        }
    }

    /* Each step keeps both opposite corners fixed. The next step uses the enlarged span. */
    for (int d = 0; d < 2; ++d) {
        const bool below = target[d] < lo[d];
        if (!below && target[d] <= hi[d]) {
            continue;
        }
        double&        knot   = below ? lo[d] : hi[d];
        const unsigned stride = d == 0 ? 2 : 1;
        while (knot != target[d]) {
            const double span = hi[d] - lo[d], limit = .9 * span;
            const double delta = target[d] - knot;
            const double next =
                std::abs(delta) <= limit ? target[d] : knot + (below ? -limit : limit);
            if (next == knot || !std::isfinite(span)) {
                return false;
            }
            const double ratio = (next - knot) / span;
            for (unsigned first : {0u, 3u - stride}) {
                const unsigned last = first + stride;
                poles[below ? first : last] += ratio * (poles[last] - poles[first]);
            }
            knot = next;
        }
    }
    for (const auto p : poles) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
    }
    chart.extendedLow_  = lo;
    chart.extendedHigh_ = hi;
    chart.poles_        = poles;
    return true;
}

}

#endif

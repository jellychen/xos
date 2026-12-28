/**
 * @file variable-order.h
 * @brief Orders the four rail ends of an unsplit planar fillet.
 * @details Adapted from SmFilletSolver::CalcFilletGeom and SmMath.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_ORDER_H
#define TS_SOLID_BLEND_VARIABLE_ORDER_H

#include "variable-launch.h"
#include "variable-trim.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Role of a vertex use in the fillet rail traversal.
 */
enum class VariableEnd {
    SAME,
    OPPOSITE,
    MATE,
    EXTENDED
};

/**
 * @brief Unordered end of a rail before decimal cleanup.
 */
struct VariableRailEnd {
    VariableEnd        role_;
    VariableConstraint point_;
};

/**
 * @brief Removes decimal noise by shifting one digit at a time, retaining native rounding.
 * @param x Original chart coordinate.
 * @return Cleaned value or the unchanged input after four tests.
 */
[[nodiscard]] inline double CleanVariableCoordinate(double x) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    double tolerance = 1.e-12 * (1. + std::abs(x));
    double value = std::floor(x), fraction = x - value, increment = 1.;
    for (unsigned i = 0; i < 4; ++i) {
        if (1. - fraction < tolerance) {
            return value + increment;
        }
        if (fraction < tolerance) {
            return value;
        }
        increment *= .1;
        fraction *= 10.;
        tolerance *= 10.;
        const double digit = std::floor(fraction);
        fraction -= digit;
        value += increment * digit;
    }
    return x;
}

/**
 * @brief Projects eligible ends onto the open linear trim and removes duplicate parameters.
 * @details Uses the full edge interval. Same-direction uses are prepended, opposite uses
 * appended. Among duplicate parameters the first contact in that order is retained.
 * @param trim Full UV edge on the selected support.
 * @param side Support index.
 * @param ends Rail ends in paired edge-use order.
 * @param ordered Output space, valid up to the returned count.
 * @param observe Optional observer of the projected parameters and insertion decisions.
 * @return Unique contact count or no value on invalid geometry or cancellation.
 */
template <class Observer = std::nullptr_t>
[[nodiscard]] std::optional<std::size_t> OrderVariableEnds(
    const VariableTrim&                 trim,
    unsigned                            side,
    std::span<const VariableRailEnd, 4> ends,
    std::array<VariableConstraint, 4>&  ordered,
    Observer                            observe = nullptr) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (side > 1) {
        return {};
    }
    std::array<unsigned, 4> indices;
    unsigned                count = 0;
    for (unsigned i = 0; i < ends.size(); ++i) {
        switch (ends[i].role_) {
        case VariableEnd::SAME:
            std::move_backward(
                indices.begin(), indices.begin() + count, indices.begin() + count + 1);
            indices[0] = i;
            ++count;
            break;
        case VariableEnd::OPPOSITE: indices[count++] = i; break;
        case VariableEnd::MATE:
        case VariableEnd::EXTENDED: break;
        }
    }
    const auto            range     = trim.spline_;
    const double          tolerance = 1.e-6 * (std::abs(range.x) + std::abs(range.y) + 1.);
    std::array<double, 4> values;
    std::size_t           size = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        auto point = ends[indices[i]].point_;
        if (!std::isfinite(point.spine_)) {
            return {};
        }
        for (auto& uv : point.uv_) {
            if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
                return {};
            }
            uv.x = CleanVariableCoordinate(uv.x);
            uv.y = CleanVariableCoordinate(uv.y);
        }
        const auto seed = trim.Project(point.uv_[side]);
        if (!seed) {
            return {};
        }
        std::size_t index  = size;
        bool        insert = true;
        for (std::size_t j = 0; j < size; ++j) {
            if (std::abs(seed->parameter_ - values[j]) < tolerance) {
                insert = false;
                break;
            }
            if (seed->parameter_ < values[j]) {
                index = j;
                break;
            }
        }
        if constexpr (!std::is_same_v<Observer, std::nullptr_t>) {
            observe(point, *seed, index, insert);
        }
        if (!insert) {
            continue;
        }
        std::move_backward(
            values.begin() + index, values.begin() + size, values.begin() + size + 1);
        std::move_backward(
            ordered.begin() + index, ordered.begin() + size, ordered.begin() + size + 1);
        values[index]  = seed->parameter_;
        ordered[index] = point;
        ++size;
    }
    return size;
}

/**
 * @brief Extends the natural UV boxes of two regular nonperiodic planes.
 * @param charts Original supports with their unextended bounds.
 * @param factor Relative domain extension on either side of each axis.
 * @param tolerance Spatial tolerance of the fillet solver.
 * @return March inputs before evaluating any station.
 */
[[nodiscard]] inline VariableMarch VariablePlaneDomains(
    const std::array<PlanarSupport, 2>& charts,
    double                              factor,
    double                              tolerance) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    VariableMarch march{};
    march.extension_ = factor;
    march.tolerance_ = tolerance;
    for (unsigned j = 0; j < 2; ++j) {
        const auto& chart     = charts[j];
        const auto  padding   = factor * (chart.high_ - chart.low_);
        march.rails_[j].low_  = chart.low_ - padding;
        march.rails_[j].high_ = chart.high_ + padding;
    }
    return march;
}

}
#endif

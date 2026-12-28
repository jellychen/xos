/**
 * @file projection-net.cc
 * @brief Clips a homogeneous control polygon using only its active end windows.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "projection-net.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {

/**
 * @brief Checks that dehomogenization has a positive denominator.
 * @param h Homogeneous pole.
 * @return True for finite coordinates and positive weight.
 */
bool ValidPole(glm::dvec4 h) noexcept {
    return h.w > 0. && std::isfinite(h.w) && std::isfinite(h.x) && std::isfinite(h.y) &&
           std::isfinite(h.z);
}

/**
 * @brief Interpolates one insertion using two independently rounded knot ratios.
 * @param p Earlier control.
 * @param q Later control.
 * @param a Lower knot.
 * @param b Upper knot.
 * @param t Cut parameter.
 * @return Interpolated pole or later pole at an empty span.
 */
glm::dvec4 Interpolate(glm::dvec4 p, glm::dvec4 q, double a, double b, double t) noexcept {
    if (!(b > a)) {
        return q;
    }
    const double alpha = (t - a) / (b - a), beta = (b - t) / (b - a);
    return q * alpha + p * beta;
}

}

/**
 * @brief Raises selected interior multiplicities in increasing parameter order.
 * @param degree Positive spline degree.
 * @param knots Full clamped knots.
 * @param controls Homogeneous poles.
 * @param cuts Strictly increasing existing interior knots.
 * @return Shared refined net or no value when insertion would exceed its bounds.
 */
std::optional<CurveData> RefineDrawing(
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const glm::dvec4> controls,
    std::span<const double>     cuts) {
    const std::size_t d = degree, n = controls.size();
    if (!d || d > 32 || n <= d || n > 131136 || knots.size() != n + d + 1) {
        return {};
    }
    CurveData out;
    out.degree_         = degree;
    auto&      p        = out.controls_;
    auto&      k        = out.knots_;
    const auto reserved = n + d * std::min(cuts.size(), (131136 - n) / d);
    p.reserve(reserved);
    k.reserve(reserved + d + 1);

    /*
     * Consume the prefix in order. Each insertion changes the last d
     * controls and appends one pole. No untouched suffix is shifted.
     */
    std::size_t cursor = 0;
    for (double t : cuts) {
        if (!(knots[d] < t && t < knots[n]) || (cursor && t <= knots[cursor - 1])) {
            return {};
        }
        const auto begin = knots.begin() + cursor;
        const auto first = std::lower_bound(begin, knots.begin() + n, t);
        if (first == knots.begin() + n || *first != t) {
            return {};
        }
        const auto last  = std::upper_bound(first, knots.begin() + n, t);
        const auto count = std::size_t(last - first);
        const auto next  = std::size_t(last - knots.begin());
        if (count > d || p.size() + n - cursor + d - count > 131136) {
            return {};
        }
        k.insert(k.end(), begin, last);
        p.insert(p.end(), controls.begin() + cursor, controls.begin() + next);
        cursor = next;
        for (std::size_t repeat = count; repeat < d; ++repeat) {
            const auto size = p.size();
            p.push_back(p.back());
            for (std::size_t i = size; i-- > size - d;) {
                const double b = knots[cursor + (i + d - size)];
                p[i]           = Interpolate(p[i - 1], p[i], k[i], b, t);
                if (!ValidPole(p[i])) {
                    return {};
                }
            }
            k.push_back(t);
        }
    }
    p.insert(p.end(), controls.begin() + cursor, controls.end());
    k.insert(k.end(), knots.begin() + cursor, knots.end());
    return out;
}

/**
 * @brief Extracts a clamped interval with independent left and right knot ratios.
 * @param degree Degree up to 32.
 * @param knots Validated nondecreasing full knots.
 * @param controls Finite positive-weight poles.
 * @param range Ordered native interval.
 * @return Local clamped net or no value on failure.
 */
std::optional<CurveData> ClipProjection(
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const glm::dvec4> controls,
    glm::dvec2                  range) {
    const auto        n = controls.size();
    const std::size_t d = degree;
    const auto [a, b]   = std::pair{range.x, range.y};
    if (!d || d > 32 || n <= d || n > 131136 || knots.size() != n + d + 1 ||
        !(a >= knots[d] && a < b && b <= knots[n])) {
        return {};
    }

    /*
     * Cropping first leaves only d+1 affected poles at either end.
     * Existing multiples are taken on the side inside the interval.
     */
    const auto begin = knots.begin();
    const auto first = std::size_t(std::upper_bound(begin + d, begin + n, a) - begin) - 1 - d;
    const auto last  = std::size_t(std::lower_bound(begin + d + 1, begin + n + 1, b) - begin);
    if (last <= first + d || last > n) {
        return {};
    }
    const auto count = last - first;
    CurveData  result{
        degree,
         {           begin + first,    begin + last + d + 1},
         {controls.begin() + first, controls.begin() + last}
    };
    auto&       k        = result.knots_;
    auto&       p        = result.controls_;
    std::size_t inserted = 0;
    while (k[1] != a) {
        if (++inserted > d || n + inserted > 131136) {
            return {};
        }
        for (std::size_t i = 1; i <= d; ++i) {
            p[i - 1] = Interpolate(p[i - 1], p[i], k[i], k[i + d], a);
        }
        std::move(k.begin() + 1, k.begin() + d + 1, k.begin());
        k[d] = a;
    }
    k[0] = a;
    while (k[count + d - 1] != b) {
        if (++inserted > 2 * d || n + inserted > 131136) {
            return {};
        }
        for (auto i = count - 1; i >= count - d; --i) {
            p[i] = Interpolate(p[i - 1], p[i], k[i], k[i + d], b);
        }
        std::move_backward(k.begin() + count, k.end() - 1, k.end());
        k[count] = b;
    }
    k.back() = b;
    if (!std::ranges::all_of(p, ValidPole)) {
        return {};
    }
    return result;
}

/**
 * @brief Lifts explicit planar controls without rescaling weights.
 * @param spline Explicit planar controls and knots.
 * @return Homogeneous controls or no value for malformed records.
 */
std::optional<std::vector<glm::dvec4>> LiftProjection(const ProjectedSpline& spline) {
    const auto  d = spline.degree_, n = static_cast<unsigned>(spline.points_.size());
    const auto& k       = spline.knots_;
    const auto& weights = spline.weights_;
    if (!d || d > 32 || n <= d || spline.points_.size() > 131136 || k.size() != n + d + 1 ||
        (!weights.empty() && weights.size() != n) || !std::ranges::is_sorted(k) ||
        !std::ranges::all_of(k, [](double x) { return std::isfinite(x); }) ||
        !(k[d] < k[n] && std::isfinite(k[n] - k[d]))) {
        return {};
    }

    std::vector<glm::dvec4> poles;
    poles.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double w = weights.empty() ? 1. : weights[i];
        if (!ValidPole(poles.emplace_back(spline.points_[i] * w, 0., w))) {
            return {};
        }
    }
    return poles;
}

/**
 * @brief Restores planar controls after insertion.
 * @param data Clamped homogeneous interval.
 * @param rational Preserve explicit weights.
 * @return Explicit planar record.
 */
ProjectedSpline PlanarNet(CurveData data, bool rational) {
    ProjectedSpline out;
    out.degree_ = data.degree_;
    out.knots_  = std::move(data.knots_);
    out.points_.reserve(data.controls_.size());
    if (rational) {
        out.weights_.reserve(data.controls_.size());
    }
    for (const auto p : data.controls_) {
        out.points_.emplace_back(glm::dvec2(p) / p.w);
        if (rational) {
            out.weights_.push_back(p.w);
        }
    }
    return out;
}

}

}

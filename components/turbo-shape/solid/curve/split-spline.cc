/**
 * @file split-spline.cc
 * @brief Splits projected splines at existing joints or refined picks.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-projection.h"

#include "curve-values.h"
#include "projection-net.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Pick = glm::dvec2;

/**
 * @brief Searches every span and bounds the tangent iteration to one sample step.
 * @param basis Validated planar knot vector.
 * @param controls Homogeneous controls.
 * @param rational True when some weight differs from one.
 * @param knots Distinct knots within the active domain.
 * @param point Euclidean target.
 * @param tolerance Scaled pick radius.
 * @return Interior parameter within tolerance or no match.
 */
std::optional<double> NearestCut(
    const Basis&                   basis,
    const std::vector<glm::dvec4>& controls,
    bool                           rational,
    std::span<const double>        knots,
    Pick                           point,
    double                         tolerance) {
    /*
     * N_CrvDerivs divides the previous basis value by its span width
     * before multiplying by either distance. The point-only evaluator
     * uses another rounding order, which can change a converged cut.
     */
    const auto evaluate = [&](double parameter) -> std::optional<std::array<glm::dvec3, 5>> {
        if (!std::isfinite(parameter)) {
            return {};
        }
        const auto                            span = basis.Span(parameter);
        std::array<std::array<double, 17>, 3> rows;
        if (!Detail::FillShortRows<false, false>(basis, span, parameter, rows)) {
            return {};
        }
        return Detail::ReduceCurve<1, glm::dvec3>(
            rows, controls.data() + span - basis.Degree(), basis.Degree(), rational);
    };
    const glm::dvec3 q(point, 0.);
    double           best = std::numeric_limits<double>::infinity(), t = 0., step = 0.;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        const double h = (knots[i] - knots[i - 1]) / 16.;
        for (int j = 0; j <= 16; ++j) {
            const double at  = knots[i - 1] + h * j;
            const auto   jet = evaluate(at);
            if (!jet) {
                return {};
            }
            const double distance = glm::distance((*jet)[0], q);
            if (distance < best) {
                t    = at;
                best = distance;
                step = h;
            }
        }
    }

    const double left = std::max(t - step, knots.front()), right = std::min(t + step, knots.back());
    for (int i = 0; i < 40; ++i) {
        const auto jet = evaluate(t);
        if (!jet) {
            return {};
        }
        const auto   derivative = (*jet)[1];
        const double den        = glm::dot(derivative, derivative);
        if (!(den > 0.)) {
            break;
        }
        const double next = std::clamp(t - glm::dot((*jet)[0] - q, derivative) / den, left, right);
        if (next == t) {
            break;
        }
        t = next;
    }
    const auto jet = evaluate(t);
    if (jet && t > knots.front() && t < knots.back() && glm::distance((*jet)[0], q) <= tolerance) {
        return t;
    }
    return {};
}

/**
 * @brief Extracts the endpoint from the right cut of the preceding span.
 * @param spline Source net.
 * @param controls Homogeneous poles.
 * @param index First occurrence of an interior knot.
 * @return The dehomogenized endpoint or no value for an invalid window.
 */
std::optional<Pick>
Joint(const ProjectedSpline& spline, std::span<const glm::dvec4> controls, std::size_t index) {
    const auto  d      = spline.degree_;
    const auto& k      = spline.knots_;
    const auto  offset = index - d - 1;
    const auto  window = std::span(k).subspan(offset, 2 * d + 2);
    if (!(window[d] < window[d + 1])) {
        return {};
    }

    /*
     * The left side of this support need not be clamped. Clipping it
     * would perturb the last pole before the right insertion.
     */
    std::array<glm::dvec4, 33> row;
    std::copy_n(controls.begin() + offset, d + 1, row.begin());
    const double u = k[index];
    for (unsigned r = 1; r <= d && window[2 * d + 1 - r] != u; ++r) {
        for (unsigned j = d; j >= r; --j) {
            const double a = window[j], b = window[j + d + 1 - r];
            if (b > a) {
                row[j] = row[j] * ((u - a) / (b - a)) + row[j - 1] * ((b - u) / (b - a));
            }
        }
    }
    if (!(row[d].w > 0.)) {
        return {};
    }
    return Pick(row[d]) / row[d].w;
}

}

/**
 * @brief Cuts an explicit planar net at on-curve picks, preferring existing knots.
 * @param spline Explicit planar controls and knots.
 * @param picks Unordered sketch locations.
 * @param relative Positive tolerance relative to the control box.
 * @return Ordered clamped pieces, empty for no cut, or no value for invalid data.
 */
std::optional<std::vector<ProjectedSpline>>
SplitSplineAt(const ProjectedSpline& spline, std::span<const glm::dvec2> picks, double relative) {
    if (!(relative > 0. && std::isfinite(relative))) {
        return {};
    }
    auto controls = Detail::LiftProjection(spline);
    if (!controls) {
        return {};
    }
    const auto& k   = spline.knots_;
    const auto  d   = spline.degree_;
    const auto  n   = controls->size();
    Pick        low = spline.points_.front(), high = low;
    for (auto p : spline.points_) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    const double tolerance = relative * (1. + std::max(high.x - low.x, high.y - low.y));
    const auto   first     = Pick(controls->front()) / controls->front().w,
               last        = Pick(controls->back()) / controls->back().w;
    std::vector<double> knots{k[d]};
    std::vector<Pick>   joints;
    for (std::size_t i = d + 1; i < n; ++i) {
        if (k[i] != knots.back() && k[i] < k[n]) {
            const auto point = Joint(spline, *controls, i);
            if (!point) {
                return {};
            }
            knots.push_back(k[i]);
            joints.push_back(*point);
        }
    }
    knots.push_back(k[n]);

    std::optional<Basis> basis;
    const bool rational = std::ranges::any_of(*controls, [](const auto& p) { return p.w != 1.; });
    std::vector<double> cuts;
    for (const Pick p : picks) {
        if (!(glm::distance(p, first) > tolerance && glm::distance(p, last) > tolerance)) {
            continue;
        }
        double                nearest = std::numeric_limits<double>::infinity();
        std::optional<double> cut;
        for (std::size_t i = 0; i < joints.size(); ++i) {
            const double distance = glm::distance(p, joints[i]);
            if (distance <= tolerance && distance < nearest) {
                nearest = distance;
                cut     = knots[i + 1];
            }
        }
        if (!cut) {
            if (!basis) {
                basis = Basis::Create(d, k);
                if (!basis) {
                    return {};
                }
            }
            cut = NearestCut(*basis, *controls, rational, knots, p, tolerance);
        }
        if (cut) {
            cuts.push_back(*cut);
        }
    }

    std::vector<ProjectedSpline> out;
    if (cuts.empty()) {
        return out;
    }
    std::ranges::sort(cuts);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    cuts.push_back(k[n]);
    out.reserve(cuts.size());
    double start = k[d];
    for (double end : cuts) {
        auto part = Detail::ClipProjection(d, k, *controls, {start, end});
        if (!part) {
            return {};
        }
        out.push_back(Detail::PlanarNet(std::move(*part), !spline.weights_.empty()));
        start = end;
    }
    return out;
}

}

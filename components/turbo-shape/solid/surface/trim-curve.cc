/**
 * @file trim-curve.cc
 * @brief Fits missing parameter curves by ordered projection and cubic interpolation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "trim-curve.h"
#include "projector.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
/**
 * @brief Interpolation intervals and the number of subintervals in each gap check.
 */
constexpr unsigned kPieces = 256;
constexpr unsigned kChecks = 4;
}

/**
 * @brief Keeps uniform knots implicit and shares consecutive endpoint controls.
 * @param range Spatial parameter range.
 */
TrimCurve::TrimCurve(glm::dvec2 range) : range_(range), controls_(3 * kPieces + 1) {
}

/**
 * @brief Covers the measured gap with the record margin when it fits the permitted range.
 * @param current Incoming tolerance, in millimeters.
 * @return New tolerance, bounded by one millimeter.
 */
std::optional<double> TrimCurve::RecordTolerance(double current) const noexcept {
    if (!(current >= 0. && current <= 1.)) {
        return {};
    }
    const auto factor   = record_gap_ <= .5 * current || 3. * record_gap_ > 1. ? 1.5 : 3.;
    const auto required = std::max(current, factor * record_gap_);
    return required <= 1. ? std::optional{required} : std::nullopt;
}

/**
 * @brief Expands the implicit parameters to triple interior and quadruple end knots.
 * @return Cubic parameter record with the same spatial parameter interval.
 */
std::optional<UVSpline> TrimCurve::ToSpline() const {
    std::array<double, 3 * kPieces + 5> knots;
    knots.front() = range_.x;
    for (unsigned i = 0; i <= kPieces; ++i) {
        std::fill_n(
            knots.begin() + 1 + 3 * i, 3, std::lerp(range_.x, range_.y, double(i) / kPieces));
    }
    knots.back() = range_.y;
    return UVSpline::Create(knots, controls_);
}

/**
 * @brief Evaluates a single uniformly spaced cubic by nested interpolation.
 * @param t Spatial parameter.
 * @param derivative Select first derivative.
 * @return Finite pair for a valid parameter.
 */
std::optional<glm::dvec2> TrimCurve::Evaluate(double t, bool derivative) const noexcept {
    if (!(range_.x <= t && t <= range_.y) || controls_.size() != 3 * kPieces + 1) {
        return {};
    }
    const auto  width = range_.y - range_.x;
    const auto  pos   = (t - range_.x) / width * kPieces;
    const auto  i     = std::min(unsigned(pos), kPieces - 1);
    const auto  u     = pos - i;
    const auto* p     = controls_.data() + 3 * i;
    const auto  a     = (1. - u) * p[0] + u * p[1];
    const auto  b     = (1. - u) * p[1] + u * p[2];
    const auto  c     = (1. - u) * p[2] + u * p[3];
    const auto  d     = (1. - u) * a + u * b;
    const auto  e     = (1. - u) * b + u * c;
    const auto  value = derivative ? (e - d) * (3. * kPieces / width) : (1. - u) * d + u * e;
    if (!std::isfinite(value.x) || !std::isfinite(value.y)) {
        return {};
    }
    return value;
}

/**
 * @brief Evaluates one point on the fitted trim.
 * @param t Original edge parameter.
 * @return UV pair on the continuous branch.
 */
std::optional<glm::dvec2> TrimCurve::Point(double t) const noexcept {
    return Evaluate(t, false);
}

/**
 * @brief Evaluates the parametric velocity of a trim.
 * @param t Original edge parameter.
 * @return Derivative in the same coordinate system as the UV points.
 */
std::optional<glm::dvec2> TrimCurve::Derivative(double t) const noexcept {
    return Evaluate(t, true);
}

/**
 * @brief Builds Catmull-Rom segments from projected samples in the final control buffer.
 * @param edge Spatial source, including both endpoints.
 * @param tolerance Maximum sampled deviation in world coordinates.
 * @param ends Optional endpoint conditions in native parameter order.
 * @return Complete checked fit or no partial result.
 */
std::optional<TrimCurve> SurfaceProjector::Fit(
    const Curve&                             edge,
    double                                   tolerance,
    std::optional<std::array<glm::dvec2, 2>> ends) const {
    if (!surface_ || !(tolerance >= 0.) || !std::isfinite(tolerance)) {
        return {};
    }
    const auto range = edge.Space().Range();
    const auto time  = [&](unsigned i) {
        return std::lerp(range.x, range.y, double(i) / (kPieces * kChecks));
    };
    TrimCurve                 result(range);
    auto&                     row = result.controls_;
    std::optional<glm::dvec2> previous;
    double                    last = range.x;
    for (unsigned i = 0; i <= kPieces; ++i) {
        const auto t = time(i * kChecks);
        if (i && !(t > last)) {
            return {};
        }
        last         = t;
        const auto p = edge.Point(t);
        if (!p) {
            return {};
        }
        auto uv = ends && (i == 0 || i == kPieces) ? std::optional{(*ends)[i != 0]}
                                                   : Project(*p, tolerance, previous);
        if (!uv) {
            return {};
        }
        if (previous) {
            for (int d = 0; d < 2; ++d) {
                const auto period = surface_.Domain().period_[d];
                if (period > 0.) {
                    (*uv)[d] += period * std::round(((*previous)[d] - (*uv)[d]) / period);
                }
            }
        }
        row[3 * i] = *uv;
        previous   = uv;
    }
    for (unsigned i = 0; i <= kPieces; ++i) {
        const auto j        = 3 * i;
        const auto velocity = (row[i == kPieces ? j : j + 3] - row[i ? j - 3 : j]) / 6.;
        if (i) {
            row[j - 1] = row[j] - velocity;
        }
        if (i < kPieces) {
            row[j + 1] = row[j] + velocity;
        }
    }
    for (unsigned i = 0; i <= kPieces * kChecks; ++i) {
        const auto t  = time(i);
        const auto p  = edge.Point(t);
        const auto uv = result.Point(t);
        if (!uv || !p) {
            return {};
        }
        const auto q = surface_.Point(uv->x, uv->y);
        if (!q) {
            return {};
        }
        const auto distance = glm::distance(*p, *q);
        if (!(distance <= tolerance)) {
            return {};
        }
        result.gap_ = std::max(result.gap_, distance);
        if (i % (kPieces * kChecks / 16) == 0) {
            result.record_gap_ = std::max(result.record_gap_, distance);
        }
    }
    return result;
}

}

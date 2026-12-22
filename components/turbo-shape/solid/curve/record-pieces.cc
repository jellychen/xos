/**
 * @file record-pieces.cc
 * @brief Extracts oriented sweep curves from finite record intervals.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "record-curve.h"
#include "arc-corner.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {
namespace {

using XYZ = glm::dvec3;
using UV  = glm::dvec2;

constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Checks the metric assumptions of the record conic constructor.
 * @param f Original conic frame.
 * @param circle Selects the arc placement error bound.
 * @return True if both directions can be used as perpendicular unit axes.
 */
bool Orthonormal(const PlaneForm& f, bool circle) noexcept {
    constexpr double kEpsilon = std::numeric_limits<double>::epsilon();
    const double tolerance = circle ? 32. * (3. * kEpsilon / (1. - 3. * kEpsilon)) : 8. * kEpsilon;
    return std::abs(glm::length(f.du_) - 1.) <= tolerance &&
           std::abs(glm::length(f.dv_) - 1.) <= tolerance &&
           std::abs(glm::dot(f.du_, f.dv_)) <= tolerance;
}

/**
 * @brief Snaps angles close to quarter turns before creating the NURBS interval.
 * @param t Radians within a turn of the origin.
 * @return Angle in degrees.
 */
double Degrees(double t) noexcept {
    const double angle   = t * (180. / std::numbers::pi);
    const double quarter = 90. * std::round(angle / 90.);
    return std::abs(angle - quarter) <= 1.e-9 ? quarter : angle;
}

/**
 * @brief Recovers the polar angle after scaling the two axes independently.
 * @param angle Parameter in degrees.
 * @param r Positive semiaxis lengths.
 * @return Positive polar angle used by the quadratic arc builder.
 */
double Polar(double angle, UV r) noexcept {
    const double t = (std::numbers::pi * angle) / 180.;
    const double a = r.x * std::cos(t), b = r.y * std::sin(t);
    const double value = (180. * std::atan2(b / r.y, a / r.x)) / std::numbers::pi;
    if (std::abs(value) <= 1.e-12) {
        return 0.;
    }
    return value < 0. ? 360. + value : value;
}

/**
 * @brief Normalizes with the same reciprocal multiplication used by the conic routines.
 * @param v Nonzero direction.
 * @return Normalized direction.
 */
XYZ Unit(XYZ v) noexcept {
    return v * (1. / glm::length(v));
}

/**
 * @brief Bounds a vector's largest absolute coordinate.
 * @param v Coordinates to bound.
 * @return The infinity norm.
 */

double Magnitude(XYZ v) noexcept {
    return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
}

/**
 * @brief Checks all degree-four Bernstein coefficients of a quadric on each quadratic span.
 * @param net Homogeneous control points sharing span endpoints.
 * @param matrix Quadratic coefficients by row.
 * @param linear Linear coefficients before doubling.
 * @param constant Constant coefficient.
 * @param size Absolute terms used to compute the constant.
 * @return True when the complete curve satisfies the implicit equation to rounding.
 */

bool OnQuadric(
    std::span<const glm::dvec4> net,
    const std::array<XYZ, 3>&   matrix,
    XYZ                         linear,
    double                      constant,
    double                      size) noexcept {
    constexpr double kE     = 20. * std::numeric_limits<double>::epsilon();
    constexpr double kGamma = kE / (1. - kE);
    const XYZ        origin(net.front());
    const XYZ        moved(
        glm::dot(matrix[0], origin), glm::dot(matrix[1], origin), glm::dot(matrix[2], origin));
    const XYZ    b = linear + moved;
    const double c = constant + glm::dot(origin, moved) + 2. * glm::dot(linear, origin);
    const double aMax =
        std::max({Magnitude(matrix[0]), Magnitude(matrix[1]), Magnitude(matrix[2])});
    for (std::size_t s = 0; s + 2 < net.size(); s += 2) {
        std::array<glm::dvec4, 3> local;
        double                    extent = 0.;
        for (int i = 0; i < 3; ++i) {
            const auto& h = net[s + i];
            const auto  p = XYZ(h) - origin * h.w;
            local[i]      = {p, h.w};
            extent        = std::max(extent, Magnitude(p));
        }
        const double scale     = extent + Magnitude(origin);
        const double tolerance = kGamma * (aMax * scale * scale + 2. * Magnitude(linear) * scale +
                                           std::max(std::abs(constant), size));
        if (!std::isfinite(tolerance)) {
            return false;
        }
        std::array<double, 5> coefficients{};
        const auto            add = [&](int i, int j, double factor) {
            if (factor == 0.) {
                return;
            }
            const auto& a = local[0];
            const auto& m = local[1];
            const auto& e = local[2];
            coefficients[0] += factor * (a[i] * a[j]);
            coefficients[1] += factor * (.5 * (a[i] * m[j] + m[i] * a[j]));
            coefficients[2] += factor * ((a[i] * e[j] + 4. * m[i] * m[j] + e[i] * a[j]) / 6.);
            coefficients[3] += factor * (.5 * (m[i] * e[j] + e[i] * m[j]));
            coefficients[4] += factor * (e[i] * e[j]);
        };
        add(3, 3, c);
        for (int i = 0; i < 3; ++i) {
            add(i, 3, 2. * b[i]);
            for (int j = 0; j < 3; ++j) {
                add(i, j, matrix[i][j]);
            }
        }
        for (double value : coefficients) {
            if (!(std::abs(value) <= tolerance)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Certifies the supporting plane and elliptic cylinder after angular closure.
 * @param net Piecewise rational quadratic representation.
 * @param ellipse Original record.
 * @return True when no span drifts off either supporting quadric.
 */

bool OnEllipse(std::span<const glm::dvec4> net, const SpatialEllipse& ellipse) noexcept {
    const auto& [o, x, y] = ellipse.frame_;
    const auto n          = glm::cross(x, y);
    if (!OnQuadric(net, {}, .5 * n, -glm::dot(n, o), glm::dot(glm::abs(n), glm::abs(o)))) {
        return false;
    }
    const UV           inverse = 1. / (ellipse.radii_ * ellipse.radii_);
    std::array<XYZ, 3> matrix;
    XYZ                ao;
    double             size = 1.;
    for (int i = 0; i < 3; ++i) {
        matrix[i] = (inverse.x * x[i]) * x + (inverse.y * y[i]) * y;
        ao[i]     = glm::dot(matrix[i], o);
        size += glm::dot(glm::abs(o[i] * matrix[i]), glm::abs(o));
    }
    return OnQuadric(net, matrix, -ao, glm::dot(o, ao) - 1., size);
}

/**
 * @brief Builds a quadratic circular arc then scales it onto the record ellipse.
 * @param ellipse Analytic record with positive radii.
 * @param interval Increasing native angles in radians.
 * @return Rational spline with degree parameters or no value on failure.
 */
std::optional<Curve> EllipsePiece(const SpatialEllipse& ellipse, UV interval) {
    const auto& frame = ellipse.frame_;
    const auto  radii = ellipse.radii_;
    double      shift = 0.;
    if (interval.y > kTurn) {
        shift = -kTurn * std::ceil((interval.y - kTurn) / kTurn);
    } else if (interval.x < -kTurn) {
        shift = kTurn * std::ceil((-kTurn - interval.x) / kTurn);
    }
    const double lo = Degrees(interval.x + shift), hi = Degrees(interval.y + shift);
    if (!(lo >= -360. && lo < hi && hi <= 360.)) {
        return {};
    }
    const double start = Polar(lo, radii);
    double       end   = Polar(hi, radii);
    if (end < start + 1.e-6) {
        end += 360.;
    }
    if (end - start > 360. - 1.e-6) {
        end = start + 360.;
    }
    const double            sweep  = end - start;
    const unsigned          count  = sweep < 91. ? 1 : sweep < 181. ? 2 : sweep < 271. ? 3 : 4;
    const double            step   = std::numbers::pi * (sweep / count) / 180.;
    const double            weight = std::cos(.5 * step);
    const XYZ               axis = Unit(frame.du_), x = Unit(axis), y = Unit(Unit(frame.dv_));
    const double            ratio = radii.y / radii.x;
    std::vector<glm::dvec4> controls;
    controls.reserve(2 * count + 1);
    const auto append = [&](const XYZ& p, double w) {
        const auto q    = (p * w) * (1. / w);
        const auto foot = frame.origin_ + x * (glm::dot(q - frame.origin_, x) / glm::dot(x, x));
        controls.emplace_back((ratio * q + (1. - ratio) * foot) * w, w);
    };
    XYZ    previous{}, tangent{};
    double angle = std::numbers::pi * start / 180.;
    for (unsigned i = 0; i <= count; ++i) {
        const double c = std::cos(angle), s = std::sin(angle);
        const auto   p = frame.origin_ + (radii.x * c) * x + (radii.x * s) * y;
        const auto   t = (-s) * x + c * y;
        if (i) {
            append(Detail::ArcCorner(previous, tangent, p, t), weight);
        }
        append(p, 1.);
        previous = p;
        tangent  = t;
        angle += step;
    }
    if (sweep > 359.99) {
        controls.back() = controls.front();
    }
    if (!OnEllipse(controls, ellipse)) {
        return {};
    }
    std::vector<double> knots;
    knots.reserve(2 * count + 4);
    knots.insert(knots.end(), 3, lo);
    for (unsigned i = 1; i < count; ++i) {
        knots.insert(knots.end(), 2, lo + (hi - lo) * (static_cast<double>(i) / count));
    }
    knots.insert(knots.end(), 3, hi);
    auto basis = Basis::Adopt(2, std::move(knots));
    if (!basis) {
        return {};
    }
    return Curve::Adopt(std::move(*basis), std::move(controls));
}

}

/**
 * @brief Extracts the ordered sweep primitives over an increasing interval.
 * @param interval Native parameter limits, in radians for conics.
 * @return Lines, an analytic circle arc or a trimmed rational spline, empty on failure.
 */
std::optional<std::vector<PlacedSegment>> RecordCurve::CurvePieces(glm::dvec2 interval) const {
    const double lo = interval.x, hi = interval.y;
    if (supports_ || !(std::isfinite(lo) && std::isfinite(hi) && lo < hi)) {
        return {};
    }
    std::vector<PlacedSegment> result;
    if (std::holds_alternative<SpatialLine>(geometry_)) {
        const auto a = Evaluate(lo), b = Evaluate(hi);
        if (!a || !b) {
            return {};
        }
        result.emplace_back(SpatialLine{a->front(), b->front()});
    } else if (const auto* path = std::get_if<std::vector<XYZ>>(&geometry_)) {
        if (path->size() < 2 || lo < 0. || hi > static_cast<double>(path->size() - 1)) {
            return {};
        }
        const auto first = static_cast<std::size_t>(lo),
                   last  = static_cast<std::size_t>(std::ceil(hi));
        result.reserve(last - first);
        const auto at = [&](std::size_t i, double t) {
            const double start = static_cast<double>(i);
            return (start + 1. - t) * (*path)[i] + (t - start) * (*path)[i + 1];
        };
        for (auto i = first; i < last; ++i) {
            const auto a = i == first ? at(i, lo) : (*path)[i];
            const auto b = i + 1 == last ? at(i, hi) : (*path)[i + 1];
            if (!Detail::Finite(a) || !Detail::Finite(b)) {
                return {};
            }
            result.emplace_back(SpatialLine{a, b});
        }
    } else if (const auto* ellipse = std::get_if<SpatialEllipse>(&geometry_)) {
        const auto& f = ellipse->frame_;
        if ((circle_ && hi - lo > kTurn) || !Orthonormal(f, circle_)) {
            return {};
        }
        if (circle_) {
            if (ellipse->radii_.x < 1.e-9 || hi - lo < 1.e-9) {
                return {};
            }
            result.emplace_back(
                SpatialArc{f.origin_, glm::cross(f.du_, f.dv_), f.du_, ellipse->radii_.x, lo, hi});
        } else {
            auto curve = EllipsePiece(*ellipse, interval);
            if (!curve) {
                return {};
            }
            result.emplace_back(std::move(*curve));
        }
    } else {
        const auto& spline = std::get<Curve>(geometry_);
        if (spline.Controls().empty()) {
            return {};
        }
        auto piece = spline.Segment(lo, hi);
        if (!piece) {
            return {};
        }
        result.emplace_back(std::move(*piece));
    }
    return result;
}

}

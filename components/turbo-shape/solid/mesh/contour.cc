/**
 * @file contour.cc
 * @brief Certifies circular segments against vertices, signed turns and chord error.
 * @details C++20 adaptation of SolidCore mesh reconstruction. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "contour.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail::Fit {
namespace {
using XY              = glm::dvec2;
constexpr double kTau = 2. * std::numbers::pi;

/**
 * @brief Measures signed double area in the section frame.
 * @param a First vector.
 * @param b Second vector.
 * @return Oriented determinant.
 */
double Turn(XY a, XY b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Fits a circle through three separated samples and verifies every chord.
 * @param ring One cap loop in canonical order.
 * @param tolerance Maximum allowed chord sagitta.
 * @param epsilon Source rounding allowance.
 * @param center Recovered center on success.
 * @return Positive radius for a verified full turn, zero otherwise.
 */
double Circle(std::span<const XY> ring, double tolerance, double epsilon, XY& center) {
    if (ring.size() < 12) {
        return 0.;
    }
    const auto a = ring[0], u = ring[ring.size() / 3] - a, v = ring[ring.size() * 2 / 3] - a;
    const auto det = 2. * Turn(u, v);
    if (std::abs(det) <= epsilon * epsilon) {
        return 0.;
    }
    center = a + XY(v.y * glm::dot(u, u) - u.y * glm::dot(v, v),
                    u.x * glm::dot(v, v) - v.x * glm::dot(u, u)) /
                     det;
    const double radius = glm::distance(center, a);
    if (!std::isfinite(radius) || radius <= epsilon) {
        return 0.;
    }
    double sweep = 0.;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto x = ring[i] - center, y = ring[(i + 1) % ring.size()] - center;
        if (std::abs(glm::length(x) - radius) > epsilon * 3.) {
            return 0.;
        }
        const auto angle = std::atan2(Turn(x, y), glm::dot(x, y));
        if (angle == 0. || angle * sweep < 0. || std::abs(angle) > std::numbers::pi / 6. + 1.e-8 ||
            radius * (1. - std::cos(angle * .5)) + epsilon * 10. > tolerance) {
            return 0.;
        }
        sweep += angle;
    }
    return std::abs(std::abs(sweep) - 2. * std::numbers::pi) <= 1.e-7 ? radius : 0.;
}

/**
 * @brief Fits a centered least-squares circle constrained by the two exact endpoints.
 * @param run Consecutive samples including both end corners.
 * @param tolerance Maximum allowed chord deviation in mm.
 * @param epsilon Mesh welding scale.
 * @return Arc for a single consistently turning run, empty otherwise.
 */
std::optional<CircularArc> Partial(std::span<const XY> run, double tolerance, double epsilon) {
    const auto   a = run.front(), b = run.back(), chord = b - a;
    const double length = std::hypot(chord.x, chord.y);
    if (length <= 10. * epsilon) {
        return {};
    }
    XY mean{};
    for (auto p : run) {
        mean += p;
    }
    mean /= static_cast<double>(run.size());
    double xx = 0., xy = 0., yy = 0., xq = 0., yq = 0.;
    for (auto p : run) {
        const auto v = p - mean;
        const auto q = glm::dot(v, v);
        xx += v.x * v.x;
        xy += v.x * v.y;
        yy += v.y * v.y;
        xq += v.x * q;
        yq += v.y * q;
    }
    const double determinant = xx * yy - xy * xy;
    if (std::abs(determinant) <= (xx + yy) * (xx + yy) * 1.e-10) {
        return {};
    }
    const auto seed   = mean + XY(yy * xq - xy * yq, xx * yq - xy * xq) / (2. * determinant);
    const auto normal = XY(-chord.y, chord.x) / length;
    const auto middle = .5 * (a + b);
    const auto center = middle + normal * glm::dot(seed - middle, normal);
    const auto first  = a - center;
    const auto radius = std::hypot(first.x, first.y);
    if (!(radius > epsilon && std::isfinite(radius))) {
        return {};
    }
    double residual = 0.;
    for (auto p : run) {
        const auto d = p - center;
        residual     = std::max(residual, std::abs(std::hypot(d.x, d.y) - radius));
        if (residual > epsilon * 5.) {
            return {};
        }
    }
    double sweep    = 0.;
    auto   previous = first;
    for (auto p : run.subspan(1)) {
        const auto next  = p - center;
        const auto angle = std::atan2(Turn(previous, next), glm::dot(previous, next));
        if (angle == 0. || angle * sweep < 0. || std::abs(angle) > std::numbers::pi / 6. + 1.e-8 ||
            radius * (1. - std::cos(.5 * angle)) + residual + epsilon * 10. > tolerance) {
            return {};
        }
        sweep += angle;
        previous = next;
    }
    if (std::abs(sweep) < .04 || std::abs(sweep) > kTau - .01) {
        return {};
    }
    return CircularArc{center, radius, std::atan2(first.y, first.x), sweep};
}

/**
 * @brief Chooses the last strongest turn to keep the closing seam outside an arc.
 * @param points Ring of distinct neighboring points, without the repeated start.
 * @return Index of the first point for run fitting.
 */
std::size_t Seam(std::span<const XY> points) {
    std::size_t start    = 0;
    double      best     = 0.;
    auto        previous = points.front() - points.back();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto next  = points[i + 1 == points.size() ? 0 : i + 1] - points[i];
        const auto angle = std::abs(std::atan2(Turn(previous, next), glm::dot(previous, next)));
        if (angle >= best) {
            start = i;
            best  = angle;
        }
        previous = next;
    }
    return start;
}
}

/**
 * @brief Preserves lines between maximal bounded circular runs.
 * @details The section graph already removes straight subdivisions on both caps.
 * Empty results keep the original vertices, including on work budget exhaustion.
 * @param points Ordered section vertices.
 * @param tolerance Maximum permitted chord deviation in mm.
 * @param epsilon Welding scale of the source mesh.
 * @return A mixed loop or a complete circle, empty for a polygon.
 */
std::vector<SketchSegment>
FitContour(std::span<const XY> points, double tolerance, double epsilon) {
    if (points.size() < 5 || points.size() > 8192 ||
        !(epsilon > 0. && 10. * epsilon < tolerance && std::isfinite(tolerance))) {
        return {};
    }
    XY center{};
    if (const auto radius = Circle(points, tolerance, epsilon, center); radius > 0.) {
        return {
            CircularArc{center, radius, 0., kTau}
        };
    }

    std::vector<XY> ring;
    ring.reserve(points.size() + 1);
    const auto seam = Seam(points);
    ring.insert(ring.end(), points.begin() + seam, points.end());
    ring.insert(ring.end(), points.begin(), points.begin() + seam + 1);

    std::vector<SketchSegment> segments;
    std::size_t                work = 0;
    for (std::size_t at = 0; at < points.size();) {
        std::size_t                last = at;
        std::optional<CircularArc> best;
        for (std::size_t end = at + 4; end < ring.size(); ++end) {
            const auto size = end - at + 1;
            work += size * 2;
            if (work > 4000000 || WorkScope::Cancelled()) {
                return {};
            }
            const auto candidate = Partial(std::span(ring).subspan(at, size), tolerance, epsilon);
            if (!candidate) {
                break;
            }
            best = candidate;
            last = end;
        }
        if (best) {
            if (segments.empty()) {
                segments.reserve(std::min(points.size(), at + 8));
                for (std::size_t i = 0; i < at; ++i) {
                    segments.emplace_back(PlanarLine{ring[i], ring[i + 1]});
                }
            }
            segments.emplace_back(*best);
            at = last;
        } else {
            if (!segments.empty()) {
                segments.emplace_back(PlanarLine{ring[at], ring[at + 1]});
            }
            ++at;
        }
    }
    return segments;
}

}

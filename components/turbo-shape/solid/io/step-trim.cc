/**
 * @file step-trim.cc
 * @brief Resolves STEP spline endpoints and extracts a continuous trim across a closed seam.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-space.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Bounds the search as in SolidCore's STEP projection routine.
 */
constexpr std::size_t kSamples = 4096;

/**
 * @brief Samples each positive knot span with a common density, retaining both endpoints.
 * @param space Native clamped spline basis.
 * @return Increasing sample locations.
 */
std::vector<double> Stations(const Basis& space) {
    const auto  knots = space.Knots();
    std::size_t spans = 0;
    for (std::size_t i = space.Degree(); i < space.Count(); ++i) {
        spans += knots[i] < knots[i + 1];
    }
    const auto          per    = std::clamp<std::size_t>(kSamples / spans, 1, 8);
    const auto          stride = (spans * per + kSamples) / kSamples;
    std::vector<double> values;
    values.reserve(1 + spans * per / stride);
    std::size_t sample = 0;
    for (std::size_t i = space.Degree(); i < space.Count(); ++i) {
        if (knots[i] < knots[i + 1]) {
            for (std::size_t j = 0; j < per; ++j) {
                if (sample++ % stride == 0) {
                    values.push_back(
                        knots[i] + (knots[i + 1] - knots[i]) * double(j) / double(per));
                }
            }
        }
    }
    values.push_back(space.Range().y);
    return values;
}

/**
 * @brief Refines a bracketed minimum without stepping past either end of a span.
 * @param lo Lower bound.
 * @param hi Upper bound.
 * @param distance Distance to the vertex at a native curve parameter.
 * @return Refined parameter.
 */
double Refine(double lo, double hi, const auto& distance) {
    constexpr double kRatio = std::numbers::phi - 1.;
    double           a = hi - kRatio * (hi - lo), b = lo + kRatio * (hi - lo);
    double           da = distance(a), db = distance(b);
    for (unsigned i = 0; i < 200; ++i) {
        if (hi - lo <= 1e-15 * (1. + std::max(std::abs(lo), std::abs(hi)))) {
            break;
        }
        if (da < db) {
            hi = b;
            b  = a;
            db = da;
            a  = hi - kRatio * (hi - lo);
            da = distance(a);
        } else {
            lo = a;
            a  = b;
            da = db;
            b  = lo + kRatio * (hi - lo);
            db = distance(b);
        }
    }
    return std::midpoint(lo, hi);
}

/**
 * @brief Searches all sampled minima, including the other end at a closed seam.
 * @param curve Native edge support.
 * @param point STEP vertex.
 * @param samples Increasing parameter stations, including both domain endpoints.
 * @param closed Whether both ends represent the seam.
 * @return Nearest parameter. An exact knot wins over a nearby refinement.
 */
double
Project(const Curve& curve, const Point& point, std::span<const double> samples, bool closed) {
    const auto distance = [&](double t) {
        const auto p = curve.Point(t);
        return p ? glm::distance(*p, point) : std::numeric_limits<double>::infinity();
    };
    std::vector<double> gaps;
    gaps.reserve(samples.size());
    for (const auto t : samples) {
        const auto d = distance(t);
        if (d == 0.) {
            return t;
        }
        gaps.push_back(d);
    }
    const auto last  = gaps.size() - 1;
    const auto index = std::size_t(std::min_element(gaps.begin(), gaps.end()) - gaps.begin());
    double     best = samples[index], gap = gaps[index];
    for (std::size_t i = 0; i <= last; ++i) {
        const bool minimum = (!i || gaps[i] < gaps[i - 1]) && (i == last || gaps[i] <= gaps[i + 1]);
        const bool seam    = closed && ((i == last && !index) || (!i && index == last));
        if (i == index || minimum || seam) {
            const auto t = Refine(samples[i ? i - 1 : i], samples[std::min(last, i + 1)], distance);
            const auto d = distance(t);
            if (d < gap) {
                gap  = d;
                best = t;
            }
        }
    }
    const auto tie = 1e-12 * (1. + glm::length(point));
    if (gaps.front() <= gap + tie) {
        return samples.front();
    }
    if (gaps.back() <= gap + tie) {
        return samples.back();
    }

    /*
     * A split vertex exported with a few ulps of coordinate noise may project
     * immediately beside an interior knot. Keep the exact knot if both the
     * parameter and position differ by no more than evaluation roundoff.
     * Otherwise a microscopic extra span can appear on just one incident face.
     */
    constexpr double kRoundoff = 64. * std::numeric_limits<double>::epsilon();
    const auto       station   = samples[index];
    const auto       knots     = curve.Space().Knots();
    if (gaps[index] <= gap + kRoundoff * (1. + glm::length(point)) &&
        std::abs(best - station) <= kRoundoff * std::max({1., std::abs(best), std::abs(station)}) &&
        std::binary_search(knots.begin(), knots.end(), station)) {
        return station;
    }
    return best;
}
}

/**
 * @brief Preserves native parameter values while relocating the seam before a wrapped trim.
 * @param curve Full supporting curve with positive weights.
 * @param start Vertex at the lower edge parameter.
 * @param end Vertex at the upper edge parameter.
 * @return Single continuous segment or failure if the interval is ambiguous or degenerate.
 */
std::optional<Curve> TrimStepCurve(Curve&& curve, const Point& start, const Point& end) {
    const auto& space = curve.Space();
    if (!space.IsClamped() || space.Count() > 4096) {
        return {};
    }
    const auto range = space.Range();
    const auto a = curve.Point(range.x), b = curve.Point(range.y);
    if (!a || !b) {
        return {};
    }
    if (*a == start && *b == end) {
        return std::move(curve);
    }

    const auto   closed   = glm::distance(*a, *b) <= std::max(1e-7, 1e-9 * (1. + glm::length(*a)));
    const auto   stations = Stations(space);
    const auto   from     = Project(curve, start, stations, closed);
    double       to       = Project(curve, end, stations, closed);
    const double period = range.y - range.x, epsilon = 1e-9 * period;
    if (closed && to <= range.x + epsilon && from > to + epsilon) {
        to = range.y;
    }
    if (from == range.x && to == range.y) {
        return std::move(curve);
    }
    if (from + epsilon < to) {
        return curve.Segment(from, to);
    }
    if (!closed || !(from > to + epsilon)) {
        return {};
    }

    /*
     * Join clamped endpoints within the model's resolution before restarting.
     * Each keeps its own weight. The subsequent full edge match still has to
     * certify the extracted interval on both neighboring supports.
     */
    if (*a != *b) {
        const auto              middle = .5 * *a + .5 * *b;
        std::vector<glm::dvec4> controls(curve.Controls().begin(), curve.Controls().end());
        for (auto* p : {&controls.front(), &controls.back()}) {
            *p = glm::dvec4(middle * p->w, p->w);
        }
        auto joined = Curve::Create(space, controls);
        if (!joined) {
            return {};
        }
        curve = std::move(*joined);
    }
    const auto turn = curve.Restart(from);
    return turn ? turn->Segment(from, to + period) : std::nullopt;
}
}

}

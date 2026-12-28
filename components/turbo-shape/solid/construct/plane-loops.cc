/**
 * @file plane-loops.cc
 * @brief Pairs endpoints and constructs the common bilinear parameter plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-loops.h"
#include "solid/affine/orthogonal.h"

#include <algorithm>
#include <numeric>
#include <glm/common.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;
/**
 * @brief Default model tolerance of a new boundary representation.
 */
constexpr double kTolerance = 1.e-5;

/**
 * @brief Finds reciprocal nearest neighbours within the feature tolerance using a sorted axis.
 * @param points Alternating start and end positions.
 * @param axis Widest box direction.
 * @param limit Maximum search distance.
 * @param mate Destination partner table.
 * @param gap Largest accepted endpoint residual.
 * @return True for a unique pairing with no branching vertices.
 */
bool PairEnds(
    std::span<const Point> points,
    int                    axis,
    double                 limit,
    std::vector<unsigned>& mate,
    double&                gap) {
    const auto            count = unsigned(points.size());
    std::vector<unsigned> order(count);
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, {}, [&](unsigned i) { return points[i][axis]; });
    std::vector<double> distance(count, limit * limit);
    mate.assign(count, count);
    for (unsigned i = 0; i < count; ++i) {
        const auto a = order[i];
        for (unsigned j = i + 1; j < count; ++j) {
            const auto b = order[j];
            const auto v = points[b] - points[a];
            if (v[axis] >= limit) {
                break;
            }
            const auto square = glm::dot(v, v);
            for (auto id : {a, b}) {
                if (square < distance[id]) {
                    distance[id] = square;
                    mate[id]     = id == a ? b : a;
                } else if (square == distance[id]) {
                    mate[id] = count;
                }
            }
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        if (mate[i] == count || mate[mate[i]] != i || !(std::sqrt(distance[i]) < limit)) {
            return false;
        }
        gap = std::max(gap, std::sqrt(distance[i]));
    }
    return gap < kTolerance;
}

/**
 * @brief Bounds the two half polygons of a quadratic or cubic Bezier span.
 * @param edge Clamped curve.
 * @param low Running lower corner.
 * @param high Running upper corner.
 */
void ExtendBox(const Curve& edge, Point& low, Point& high) {
    const auto add = [&](glm::dvec4 pole) {
        const auto p = Point(pole) / pole.w;
        low          = glm::min(low, p);
        high         = glm::max(high, p);
    };
    const auto poles = edge.Controls();
    if (poles.size() != edge.Space().Degree() + 1 || (poles.size() != 3 && poles.size() != 4)) {
        std::ranges::for_each(poles, add);
        return;
    }
    const auto a = .5 * (poles[0] + poles[1]), b = .5 * (poles[poles.size() - 2] + poles.back());
    add(poles.front());
    add(a);
    if (poles.size() == 4) {
        const auto m = .5 * (poles[1] + poles[2]);
        add(.5 * (a + m));
        add(.5 * (m + b));
    }
    add(b);
    add(poles.back());
}

/**
 * @brief Adds the midpoint or closed-curve samples in directed order.
 * @param curve Spatial edge.
 * @param forward Direction of traversal.
 * @param normal Accumulated loop normal.
 * @param sum Sum of plane base samples.
 * @param count Number of samples.
 * @return True if each evaluation succeeded.
 */
bool Accumulate(const Curve& curve, bool forward, Point& normal, Point& sum, unsigned& count) {
    const auto poles  = curve.Controls();
    auto       a      = Point(poles.front()) / poles.front().w;
    auto       c      = Point(poles.back()) / poles.back().w;
    const bool closed = glm::distance(a, c) < kTolerance;
    const auto range  = curve.Space().Range();
    const auto sample = [&](double ratio) {
        return curve.Point(range.x + ratio * (range.y - range.x));
    };
    const auto b = sample(closed ? .3 : .5);
    if (!b) {
        return false;
    }
    if (closed) {
        const auto p = sample(.6);
        if (!p) {
            return false;
        }
        c = *p;
    }
    if (!forward) {
        std::swap(a, c);
    }
    const auto add = [&](Point p, Point q) {
        normal.x += (p.y - q.y) * (p.z + q.z);
        normal.y += (p.z - q.z) * (p.x + q.x);
        normal.z += (p.x - q.x) * (p.y + q.y);
        sum += p;
        ++count;
    };
    add(a, *b);
    add(*b, c);
    if (closed) {
        add(c, a);
    }
    return true;
}
}

/**
 * @brief Orders endpoint pairs, accumulates oriented plane samples and fits the shared support.
 * @param edges Valid clamped spatial curves in input order.
 * @param support Optional fixed support for retrimming an existing sheet.
 * @return True when every curve belongs to one unambiguous planar cycle.
 */
bool PlaneLoops::Order(std::span<const Curve> edges, const PlanarChart* support) {
    auto& low  = chart_.low_;
    auto& high = chart_.high_;
    low        = Point(1.e9);
    high       = -low;
    std::vector<Point> points;
    points.reserve(edges.size() * 2);
    for (const auto& curve : edges) {
        const auto poles = curve.Controls();
        if (!curve.Space().IsClamped() || poles.size() > 100000) {
            return false;
        }
        for (const auto p : poles) {
            if (!(p.w > 1.e-12 && p.w < 1.e12)) {
                return false;
            }
            const auto q = Point(p) / p.w;
            if (!glm::all(glm::lessThanEqual(glm::abs(q), Point(1.e9)))) {
                return false;
            }
        }
        ExtendBox(curve, low, high);
        points.push_back(Point(poles.front()) / poles.front().w);
        points.push_back(Point(poles.back()) / poles.back().w);
        if (glm::distance(points.back(), points[points.size() - 2]) < 2. * kTolerance) {
            const auto r        = curve.Space().Range();
            auto       previous = points[points.size() - 2];
            double     length   = 0.;
            for (unsigned i = 1; i <= 5; ++i) {
                const auto p = curve.Point(i == 5 ? r.y : r.x + double(i) / 5. * (r.y - r.x));
                if (!p) {
                    return false;
                }
                length += glm::distance(*p, previous);
                previous = *p;
            }
            if (length < 2. * kTolerance) {
                return false;
            }
        }
    }

    const auto   center = low + .5 * (high - low), extent = high - low;
    const double radius = glm::length(high - center);
    const int    xy     = extent.y > extent.x ? 1 : 0;
    if (!PairEnds(
            points,
            extent.z > extent[xy] ? 2 : xy,
            std::max(kTolerance, radius / 1000.),
            mate_,
            residual_)) {
        return false;
    }

    /*
     * Each unseen seed starts in its native direction.
     */
    std::vector<unsigned char> seen(edges.size());
    Point                      base{}, normal{};
    unsigned                   count = 0;
    for (unsigned i = 0; i < edges.size(); ++i) {
        if (seen[i]) {
            continue;
        }
        auto&    loop = cycles_.emplace_back();
        Point    local{};
        unsigned start = 2 * i;
        do {
            const auto id      = start / 2;
            const bool forward = !(start % 2);
            if (seen[id] || !Accumulate(edges[id], forward, local, base, count)) {
                return false;
            }
            seen[id] = 1;
            loop.emplace_back(id, forward);
            start = mate_[start ^ 1u];
        } while (start != 2 * i);
        if (!Unitize(local)) {
            return false;
        }
        normal = cycles_.size() == 1
                     ? local
                     : .5 * (glm::dot(normal, local) < 0. ? normal - local : normal + local);
    }
    if (support) {
        chart_.frame_     = support->frame_;
        chart_.scale_     = support->scale_;
        chart_.minimum_v_ = support->minimum_v_;
        corners_[0]       = chart_.frame_.origin_;
    } else {
        if (!count || !Unitize(normal)) {
            return false;
        }
        base /= double(count);
        /*
         * Each point sequence normalizes the shared plane normal in place.
         */
        for (std::size_t i = 0; i < cycles_.size(); ++i) {
            if (!Unitize(normal)) {
                return false;
            }
        }
        Point dummy = normal, x{}, y{};
        if (!OrthogonalFrame(dummy, x, y)) {
            return false;
        }
        if (glm::dot(normal, glm::cross(x, y)) < 0.) {
            y = -y;
        }
        x *= (1.1 * radius);
        y *= (1.1 * radius);
        const auto origin = center - glm::dot(center - base, normal) * normal;
        corners_          = {origin - x - y, origin + x - y, origin - x + y, origin + x + y};
        auto u = corners_[1] - corners_[0], v = corners_[2] - corners_[0];
        chart_.scale_ = {glm::length(u), glm::length(v)};
        if (!Unitize(u) || !Unitize(v) || std::abs(glm::dot(u, v)) > 1.e-10) {
            return false;
        }
        chart_.frame_ = {corners_[0], u, v};
    }
    const auto& u = chart_.frame_.du_;
    const auto& v = chart_.frame_.dv_;
    /*
     * The analytic plane regenerates its net by evaluating the unit domain.
     */
    corners_[1] = corners_[0] + u * chart_.scale_.x;
    corners_[2] = corners_[0] + v * chart_.scale_.y;
    corners_[3] = corners_[1] + v * chart_.scale_.y;

    /*
     * Reserve the actual inverse projection error in the rendering budget.
     */
    double error = 0.;
    for (const auto& curve : edges) {
        for (const auto p : curve.Controls()) {
            const auto delta = Point(p) / p.w - corners_[0];
            error            = std::max(
                error, glm::length(delta - glm::dot(delta, u) * u - glm::dot(delta, v) * v));
        }
    }
    residual_ += error;
    return residual_ < kTolerance;
}
}

}

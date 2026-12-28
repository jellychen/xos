/**
 * @file display-edges.cc
 * @brief Computes common edge samples at the finer of the adjacent face sizes.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#include "display-rules.h"
#include "solid/topo/body.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace Detail {
namespace {

using Point = glm::dvec3;

constexpr double      kInfinity = std::numeric_limits<double>::infinity();
constexpr std::size_t kMaxNodes = 20000;

/**
 * @brief Measures twice the largest radius around the centroid of vertices and quarter points.
 * @param shell Native incidence and spatial curves.
 * @return Orientation-independent body extent.
 */
double Extent(const Boundary& shell) {
    auto samples = shell.vertices_;
    samples.reserve(samples.size() + 3 * shell.edges_.size());
    for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
        for (const double t : {.25, .5, .75}) {
            if (const auto p = shell.EdgePoint(e, t)) {
                samples.push_back(*p);
            }
        }
    }
    Point center{};
    for (const auto p : samples) {
        center += p;
    }
    if (samples.empty()) {
        return 0.;
    }
    center *= 1. / double(samples.size());
    double radius = 0.;
    for (const auto p : samples) {
        radius = std::max(radius, glm::distance(p, center));
    }
    return 2. * radius;
}

/**
 * @brief Bounds triangle size from the normal change at a nine-by-nine set of cell centers.
 * @param s Native surface chart.
 * @param rules Body extent and chord settings.
 * @return Side budget in model units, unlimited on a plane.
 */
double FaceSize(const Surface& s, const DisplayRules& rules) noexcept {
    if (std::holds_alternative<PlaneForm>(*s.Form())) {
        return kInfinity;
    }
    const auto& ranges = s.Domain().range_;
    if (!ranges[0] || !ranges[1]) {
        return rules.side_;
    }
    const auto   u = *ranges[0], v = *ranges[1];
    const double du = u.y - u.x, dv = v.y - v.x;
    double       curvature = 0.;
    for (int i = 0; i < 9; ++i) {
        for (int j = 0; j < 9; ++j) {
            const double a = u.x + du * (i + .5) / 9., b = v.x + dv * (j + .5) / 9.;
            const auto   point = s.Jet(a, b, 1);
            if (!point) {
                continue;
            }
            const auto n = point->Normal();
            if (!n) {
                continue;
            }
            for (int k = 0; k < 2; ++k) {
                const auto other =
                    s.Jet(a + (k == 0 ? du * 1.e-3 : 0.), b + (k == 1 ? dv * 1.e-3 : 0.), 1);
                if (other) {
                    const auto   m      = other->Normal();
                    const double length = glm::distance(point->point_, other->point_);
                    if (m && length > 0.) {
                        curvature = std::max(curvature, glm::distance(*m, *n) / length);
                    }
                }
            }
        }
    }
    if (!(curvature > 0.) || !std::isfinite(curvature)) {
        return rules.side_;
    }
    const double radius = 1. / curvature;
    double       across = std::sqrt(8. * radius * rules.chord_);
    if (std::isfinite(rules.angle_) &&
        radius * (1. - std::cos(.5 * rules.angle_)) > rules.chord_ * 1.e-3) {
        across = std::min(across, radius * rules.angle_);
    }
    return std::max(rules.chord_, std::min(rules.side_, std::max(2. * across, rules.side_ * .25)));
}

/**
 * @brief Applies depth-first quarter-point bisection without resampling a parent midpoint.
 */
class EdgeSampler {
public:

    /**
     * @brief Binds the shared edge and its two output arrays.
     * @param shell Inspected source boundary.
     * @param index Native edge index.
     * @param rules Chord and angle settings.
     * @param side Maximum side of the closer-spaced neighbour.
     * @param points Destination polyline.
     * @param parameters Corresponding curve fractions.
     */
    EdgeSampler(
        const Boundary&      shell,
        std::size_t          index,
        const DisplayRules&  rules,
        double               side,
        std::vector<Point>&  points,
        std::vector<double>& parameters)
        : shell_(shell),
          index_(index),
          rules_(rules),
          side_(side),
          points_(points),
          parameters_(parameters) {
    }

    /**
     * @brief Preserves exact vertex coordinates even when curve endpoint rounding differs.
     * @return True for a completed edge in increasing parameter order.
     */
    bool Sample() {
        const auto pair = shell_.edges_[index_];
        const auto from = shell_.uses_[pair.x].vertex_, to = shell_.uses_[pair.y].vertex_;
        const auto front = shell_.vertices_[from], back = shell_.vertices_[to];
        if (!shell_.geometry_ || !shell_.geometry_->curves_[index_]) {
            const double requested = std::ceil(glm::distance(front, back) / side_);
            if (!(requested < double(kMaxNodes))) {
                return false;
            }
            const auto count = std::max<std::size_t>(1, static_cast<std::size_t>(requested));
            points_.reserve(count + 1);
            parameters_.reserve(count + 1);
            for (std::size_t k = 0; k < count; ++k) {
                const double t = double(k) / double(count);
                points_.push_back(front + (back - front) * t);
                parameters_.push_back(t);
            }
            points_.push_back(back);
            parameters_.push_back(1.);
            return true;
        }
        points_.push_back(front);
        parameters_.push_back(0.);
        const unsigned count = from == to ? 4 : 1;
        auto           start = shell_.EdgePoint(index_, 0.);
        for (unsigned i = 0; i < count; ++i) {
            const double a = double(i) / count, b = double(i + 1) / count;
            const auto   end = shell_.EdgePoint(index_, b);
            const auto   mid = shell_.EdgePoint(index_, .5 * (a + b));
            if (!start || !end || !mid || !Divide(a, b, *start, *end, *mid, 0)) {
                return false;
            }
            start = end;
        }
        points_.back()     = back;
        parameters_.back() = 1.;
        return true;
    }

private:

    /**
     * @brief Keeps a segment only when its sag, side and angular turn satisfy every limit.
     * @param a Lower parameter.
     * @param b Upper parameter.
     * @param p First point.
     * @param q Last point.
     * @param m Curve midpoint.
     * @param depth Current subdivision depth.
     * @return True on complete refinement, false on a cap or failed evaluation.
     */
    bool Divide(double a, double b, Point p, Point q, Point m, unsigned depth) {
        const auto first = shell_.EdgePoint(index_, a + .25 * (b - a));
        const auto last  = shell_.EdgePoint(index_, a + .75 * (b - a));
        if (!first || !last || points_.size() >= kMaxNodes) {
            return false;
        }
        const Point  d        = q - p;
        const double len2     = glm::dot(d, d);
        const auto   distance = [&](Point x) {
            const double f = len2 > 0. ? std::clamp(glm::dot(x - p, d) / len2, 0., 1.) : 0.;
            return glm::distance(x, p + f * d);
        };
        const double sag   = std::max({distance(*first), distance(m), distance(*last)});
        const double scale = glm::distance(m, p) * glm::distance(q, m);
        const double bend =
            scale > 0. ? 2. * std::acos(std::clamp(glm::dot(m - p, q - m) / scale, -1., 1.)) : 0.;
        if (glm::length(d) <= side_ * (1. + 1.e-9) && sag <= rules_.chord_ &&
            bend <= std::numbers::pi * .5 * (1. + 1.e-9) && !rules_.Exceeds(bend, sag)) {
            points_.push_back(q);
            parameters_.push_back(b);
            return true;
        }
        const double t = .5 * (a + b);
        return depth < 24 && Divide(a, t, p, m, *first, depth + 1) &&
               Divide(t, b, m, q, *last, depth + 1);
    }

    /**
     * @brief Borrowed native edge and refinement budgets.
     */
    const Boundary&     shell_;
    std::size_t         index_;
    const DisplayRules& rules_;
    double              side_;

    /**
     * @brief Ordered sample positions and parameters.
     */
    std::vector<Point>&  points_;
    std::vector<double>& parameters_;
};
}

/**
 * @brief Samples the edge table once in record order.
 * @param body Current immutable solid.
 * @param rules Normalized display settings.
 * @param plan Surface views and destination polylines.
 * @param stations Fractions for each directed trim lookup.
 * @param sizes Target size of each support.
 * @return True when every edge has a complete ordered polyline.
 */
bool DisplayEdges(
    const Body&                       body,
    DisplayRules&                     rules,
    TessPlan&                         plan,
    std::vector<std::vector<double>>& stations,
    std::vector<double>&              sizes) {
    const auto& shell = body.Shell();
    const auto  n     = shell.edges_.size();
    rules.side_       = shell.geometry_ ? std::max(.2 * Extent(shell), rules.chord_) : kInfinity;
    sizes.reserve(plan.surfaces_.size());
    for (const auto& s : plan.surfaces_) {
        sizes.push_back(FaceSize(s, rules));
    }
    plan.edges_.resize(n);
    stations.resize(n);
    plan.edge_faces_.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto pair = body.EdgeFaces(i);
        if (!pair) {
            return false;
        }
        const auto [a, b] = std::pair{pair->x, pair->y};
        auto& uses        = plan.edge_faces_.emplace_back();
        uses.reserve(2);
        uses.push_back(a);
        if (b != a) {
            uses.push_back(b);
        }
        const double side = std::min(sizes[a], sizes[b]);
        if (!EdgeSampler(shell, i, rules, side, plan.edges_[i], stations[i]).Sample()) {
            return false;
        }
    }
    return true;
}
}

}

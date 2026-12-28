/**
 * @file outline.cc
 * @brief Queries proximity and connects projected outline endpoints.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "outline.h"

#include "outline-math.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Outline {

namespace Detail {

/**
 * @brief Evaluates the rational quadratic without building a spline.
 * @param g Quadratic span.
 * @param t Unit interval parameter.
 * @return Cartesian sample.
 */
glm::dvec2 Sample(const ProjectedConic& g, double t) noexcept {
    const double w = g.rho_ / std::max(1. - g.rho_, 1.e-9);
    const double a = (1. - t) * (1. - t), m = 2. * t * (1. - t) * w, b = t * t;
    return (g.start_ * a + g.apex_ * m + g.end_ * b) / std::max(a + m + b, 1.e-12);
}

}

namespace {

using Point = glm::dvec2;

/**
 * @brief Visits borrowed open endpoints without copying any spline storage.
 * @param piece Mutable or const primitive.
 * @param visit Callable accepting both endpoint references.
 * @return False if there is no open interval.
 */
template <class Geometry, class Visitor>
bool Ends(Geometry& piece, Visitor visit) {
    if (auto* line = std::get_if<PlanarLine>(&piece)) {
        return visit(line->front(), line->back());
    }
    if (auto* arc = std::get_if<Arc>(&piece)) {
        return visit(arc->start_, arc->end_);
    }
    if (auto* conic = std::get_if<ProjectedConic>(&piece)) {
        return visit(conic->start_, conic->end_);
    }
    if (auto* net = std::get_if<Spline>(&piece); net && !net->periodic_ && !net->points_.empty()) {
        return visit(net->points_.front(), net->points_.back());
    }
    return false;
}

/**
 * @brief Tests one chord including both ends.
 * @param point Query point.
 * @param a Chord start.
 * @param b Chord end.
 * @param tolerance Distance including any approximation allowance.
 * @return Whether the nearest point is inside the allowance.
 */
bool OnChord(Point point, Point a, Point b, double tolerance) noexcept {
    const Point  d      = b - a;
    const double square = glm::dot(d, d);
    const double t      = square > 0. ? std::clamp(glm::dot(point - a, d) / square, 0., 1.) : 0.;
    return SketchDistance(point, a + d * t) <= tolerance;
}

/**
 * @brief Visits the reference chord sequence without allocating a sample buffer.
 * @param point Local query.
 * @param tolerance Combined tolerance.
 * @param count Number of chords.
 * @param sample Evaluator receiving a normalized parameter.
 * @return True at the first hit.
 */
template <class Evaluator>
bool OnPath(Point point, double tolerance, int count, Evaluator sample) noexcept {
    Point a = sample(0.);
    for (int i = 1; i <= count; ++i) {
        const Point b = sample(double(i) / count);
        if (OnChord(point, a, b, tolerance)) {
            return true;
        }
        a = b;
    }
    return false;
}

}

/**
 * @brief Tests proximity using the outline chord tolerances.
 * @param piece Primitive to inspect.
 * @param point Query in sketch units.
 * @param tolerance Absolute distance allowance.
 * @return False for points and splines, otherwise the outline proximity test.
 */
bool Near(const Piece& piece, glm::dvec2 point, double tolerance) noexcept {
    if (auto* line = std::get_if<PlanarLine>(&piece)) {
        return OnChord(point, line->front(), line->back(), tolerance);
    }
    if (auto* circle = std::get_if<SketchCircle>(&piece)) {
        return std::abs(SketchDistance(point, circle->center_) - circle->radius_) <= tolerance;
    }
    if (auto* arc = std::get_if<Arc>(&piece)) {
        if (SketchDistance(point, arc->start_) <= tolerance ||
            SketchDistance(point, arc->end_) <= tolerance) {
            return true;
        }
        const double radius = SketchDistance(arc->center_, arc->start_);
        return std::abs(SketchDistance(point, arc->center_) - radius) <= tolerance &&
               Detail::Sweep({arc->center_, arc->start_, point}) <= Detail::Sweep(*arc);
    }
    if (auto* g = std::get_if<ProjectedConic>(&piece)) {
        const double size =
            std::max(SketchDistance(g->start_, g->end_), SketchDistance(g->start_, g->apex_));
        return OnPath(
            point, tolerance + 1.e-5 * size, 256, [g](double t) { return Detail::Sample(*g, t); });
    }
    if (auto* e = std::get_if<ProjectedEllipse>(&piece)) {
        const Point  u    = e->major_end_ - e->center_;
        const double size = SketchDistance(e->center_, e->major_end_);
        const Point  v    = Point(-u.y, u.x) / std::max(size, 1.e-12) * e->minor_;
        return OnPath(point, tolerance + 1.e-5 * size, 1024, [&](double t) {
            const double angle = 2. * std::numbers::pi * t;
            return e->center_ + u * std::cos(angle) + v * std::sin(angle);
        });
    }
    return false;
}

/**
 * @brief Snaps open endpoints to the first previously accepted endpoint within the gap.
 * @param pieces Geometry updated in traversal order.
 * @param gap Maximum distance in sketch units.
 */
void MeetAtSharedEnds(std::span<Piece> pieces, double gap) {
    std::vector<Point> seen;
    seen.reserve(pieces.size() * 2);

    /*
     * Only original representatives enter the list. Chained short gaps
     * must not drag a later point beyond the first representative.
     */
    const auto snap = [&](Point& p) {
        for (Point q : seen) {
            if (SketchDistance(p, q) <= gap) {
                p = q;
                return;
            }
        }
        seen.push_back(p);
    };
    for (auto& piece : pieces) {
        Ends(piece, [&](Point& a, Point& b) {
            snap(a);
            snap(b);
            return true;
        });
    }
}

/**
 * @brief Locates lines bridging the interiors of two distinct open pieces.
 * @param pieces Collection of three to 512 primitives.
 * @param tolerance Finite nonnegative distance allowance.
 * @return Input indices in order or no result for invalid inputs or no matches.
 */
std::optional<std::vector<std::size_t>> InteriorLineIndexes(
    std::span<const Piece> pieces,
    double                 tolerance) {
    if (!std::isfinite(tolerance) || tolerance < 0. || pieces.size() < 3 || pieces.size() > 512) {
        return {};
    }

    std::vector<std::size_t> result;
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        const auto* line = std::get_if<PlanarLine>(&pieces[k]);
        if (!line) {
            continue;
        }

        /*
         * Once either endpoint has a host, only a different host for
         * the other endpoint can prove this is an interior bridge.
         */
        bool first = false, last = false;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (i == k) {
                continue;
            }
            const auto inside = [&](Point p) {
                return Ends(pieces[i], [&](Point a, Point b) {
                    return SketchDistance(a, p) > tolerance && SketchDistance(b, p) > tolerance &&
                           Near(pieces[i], p, tolerance);
                });
            };
            const bool left  = (!first || last) && inside(line->front());
            const bool right = (!last || first) && inside(line->back());
            if ((first && right) || (last && left)) {
                result.push_back(k);
                break;
            }
            first |= left;
            last |= right;
        }
    }
    if (result.empty()) {
        return {};
    }
    return result;
}

}

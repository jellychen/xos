/**
 * @file sampling.cc
 * @brief Supports uniform chords, chord error control and adaptive angular subdivision.
 */

#include "sampling.h"
#include "profile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <clipper2/clipper.h>

namespace XOS::Font::Detail {
namespace {

/**
 * @brief Evaluate a curved span without introducing new control points.
 * @param start Previous command endpoint.
 * @param curve Quadratic or cubic destination command.
 * @param t Interior parameter between zero and one.
 * @return Point in model coordinates.
 */
Point Evaluate(Point start, const Curve& curve, double t) noexcept {
    /*
     * Bernstein weights preserve each curve's original degree.
     */
    const double u = 1.0 - t;
    if (curve.verb_ == Verb::QUADRATIC) {
        return u * u * start + 2.0 * u * t * curve.first_ + t * t * curve.end_;
    }
    return u * u * u * start + 3.0 * u * u * t * curve.first_ + 3.0 * u * t * t * curve.second_ +
           t * t * t * curve.end_;
}

/**
 * @brief Bound the chord error using the maximum second derivative of a Bézier.
 * @param start Previous endpoint.
 * @param curve Curved command to subdivide.
 * @param tolerance Target deviation in model units.
 * @return Chord count in the supported range.
 */
unsigned Subdivisions(Point start, const Curve& curve, double tolerance) noexcept {
    /*
     * For n equal intervals the error is at most max |B''| / (8 n²).
     * A cubic's second derivative is linear, so its endpoint norms suffice.
     */
    const bool  cubic = curve.verb_ == Verb::CUBIC;
    const Point first = start - 2.0 * curve.first_ + (cubic ? curve.second_ : curve.end_);
    double      bound = std::hypot(first.x_, first.y_);
    if (cubic) {
        const Point last = curve.first_ - 2.0 * curve.second_ + curve.end_;
        bound            = std::max(bound, std::hypot(last.x_, last.y_));
    }
    const double count = std::sqrt((cubic ? 0.75 : 0.25) * bound / tolerance);
    return static_cast<unsigned>(
        std::ceil(std::clamp(count, 1.0, static_cast<double>(kMaxCurveSegments))));
}

/**
 * @brief One leaf in the adaptive split heap, ordered by remaining tangent rotation.
 */
struct Span {
    /**
     * @brief Cubic controls including both endpoints, in model coordinates.
     */
    std::array<Point, 4> points_;

    /**
     * @brief Parameter interval in the original command for restoring drawing order.
     */
    double begin_;
    double end_;

    /**
     * @brief Sum of unsigned control polygon turns in radians.
     */
    double turn_;
};

/**
 * @brief Bound angular variation without cancelling the two bends of an inflection.
 * @param points Cubic control polygon in drawing order.
 * @return Absolute turning in radians, ignoring repeated controls.
 */
double Turning(const std::array<Point, 4>& points) noexcept {
    /*
     * The derivative lies in the hull of the directed control edges. Small turns
     * between these edges bound changes in tangent direction on the entire span.
     */
    Point  previous;
    double angle = 0.0;
    for (unsigned i = 1; i < points.size(); ++i) {
        const Point edge = points[i] - points[i - 1];
        if (edge.x_ == 0 && edge.y_ == 0) {
            continue;
        }
        if (previous.x_ != 0 || previous.y_ != 0) {
            angle += std::atan2(
                std::abs(Cross(previous, edge)), previous.x_ * edge.x_ + previous.y_ * edge.y_);
        }
        previous = edge;
    }
    return angle;
}

/**
 * @brief Spend the remaining chord budget on the subspan with the greatest turn.
 * @param start Current path point.
 * @param curve Quadratic or cubic command.
 * @param options Angular threshold and maximum number of chords.
 * @param heap Reusable scratch storage owned by this sampling pass.
 * @throws std::bad_alloc If the heap cannot grow.
 */
void SplitByTurn(
    Point              start,
    const Curve&       curve,
    const Extrusion&   options,
    std::vector<Span>& heap) {
    /*
     * Degree elevation preserves the quadratic exactly and permits a common
     * de Casteljau split for both outline formats.
     */
    std::array<Point, 4> points{start, curve.first_, curve.second_, curve.end_};
    if (curve.verb_ == Verb::QUADRATIC) {
        points[1] = start + (2.0 / 3.0) * (curve.first_ - start);
        points[2] = curve.end_ + (2.0 / 3.0) * (curve.first_ - curve.end_);
    }
    heap.clear();
    heap.push_back({points, 0.0, 1.0, Turning(points)});
    while (heap.size() < std::min(options.max_curve_segments_, kMaxCurveSegments) &&
           heap.front().turn_ > options.curvature_threshold_) {
        /*
         * A split replaces one chord with two. Never exceed the per-command budget,
         * even when the requested angle is smaller than machine resolution.
         */
        std::ranges::pop_heap(heap, {}, &Span::turn_);
        const Span parent = heap.back();
        heap.pop_back();
        const double middle = (parent.begin_ + parent.end_) * 0.5;
        if (middle == parent.begin_ || middle == parent.end_) {
            heap.push_back({parent.points_, parent.begin_, parent.end_, 0.0});
            std::ranges::push_heap(heap, {}, &Span::turn_);
            continue;
        }

        /*
         * Both children use the very same midpoint to avoid cracks at the join.
         */
        const auto& [a, b, c, d]          = parent.points_;
        const Point                ab     = 0.5 * (a + b);
        const Point                bc     = 0.5 * (b + c);
        const Point                cd     = 0.5 * (c + d);
        const Point                left   = 0.5 * (ab + bc);
        const Point                right  = 0.5 * (bc + cd);
        const Point                center = 0.5 * (left + right);
        const std::array<Point, 4> first{a, ab, left, center};
        const std::array<Point, 4> second{center, right, cd, d};
        heap.push_back({first, parent.begin_, middle, Turning(first)});
        std::ranges::push_heap(heap, {}, &Span::turn_);
        heap.push_back({second, middle, parent.end_, Turning(second)});
        std::ranges::push_heap(heap, {}, &Span::turn_);
    }
    std::ranges::sort(heap, {}, &Span::begin_);
}

}

/**
 * @brief Sample commands directly into the clipping grid and resolve overlapping fills.
 * @param outline Path beginning with MOVE.
 * @param options Settings for fixed or adaptive chords and their upper bound.
 * @param tolerance Preferred chord deviation in model units.
 * @param step Model units per integer coordinate.
 * @return Disjoint oriented paths, empty for invalid input or an empty fill.
 * @throws std::bad_alloc If sampling or union storage cannot grow.
 * @throws std::length_error If a path exceeds container capacity.
 */
Clipper2Lib::Paths64
Flatten(std::span<const Curve> outline, const Extrusion& options, double tolerance, double step) {
    /*
     * Append authored endpoints exactly once. Clipper closes paths and drops
     * consecutive duplicate samples, including an explicit return to the start.
     */
    Clipper2Lib::Paths64 paths;
    std::vector<Span>    heap;
    Point                start;
    for (const auto& curve : outline) {
        switch (curve.verb_) {
        case Verb::MOVE:      paths.emplace_back(); break;
        case Verb::LINE:      break;
        case Verb::QUADRATIC:
        case Verb::CUBIC:     {
            /*
             * Each adaptive leaf except the last contributes an interior endpoint.
             * Reuse the heap across commands instead of allocating per curve.
             */
            if (options.curve_segments_ == 0 && options.curvature_threshold_ > 0.0) {
                SplitByTurn(start, curve, options, heap);
                for (std::size_t i = 1; i < heap.size(); ++i) {
                    const Point point = heap[i].points_.front();
                    paths.back().emplace_back(point.x_ / step, point.y_ / step);
                }
                break;
            }

            /*
             * The second derivative varies between spans even within a single glyph.
             */
            const unsigned requested = options.curve_segments_ == 0
                                           ? Subdivisions(start, curve, tolerance)
                                           : options.curve_segments_;
            const unsigned segments =
                std::min({requested, options.max_curve_segments_, kMaxCurveSegments});
            for (unsigned i = 1; i < segments; ++i) {
                /*
                 * Avoid rounding controls before interpolation.
                 */
                const auto point = Evaluate(start, curve, static_cast<double>(i) / segments);
                paths.back().emplace_back(point.x_ / step, point.y_ / step);
            }
            break;
        }
        default: return {};
        }
        start = curve.end_;
        paths.back().emplace_back(start.x_ / step, start.y_ / step);
    }

    /*
     * Remove straight-through samples before triangulation. Otherwise a cap can
     * skip a wall vertex and leave a T-junction at the seam.
     */
    Clipper2Lib::Clipper64 clipper;
    clipper.PreserveCollinear(false);
    clipper.AddSubject(paths);
    paths.clear();
    if (!clipper.Execute(Clipper2Lib::ClipType::Union, Clipper2Lib::FillRule::NonZero, paths)) {
        return {};
    }
    return paths;
}

}

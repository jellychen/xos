/**
 * @file flatten.cc
 * @brief Adaptive cubic Bézier flattening and contour extraction.
 */

#include "flatten.h"
#include "fixed-cubic.h"
#include "../core/failure.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Place a curve junction between its exact position and a quarter-pixel scan row.
 * @param point Original device-space endpoint.
 * @param budget Maximum allowed vertical movement in device pixels.
 * @return Adjusted endpoint with its original abscissa.
 */
[[nodiscard]] Point AlignJunction(Point point, double budget) noexcept {
    /*
     * Keep half the original phase so nearby edges cannot collapse onto a
     * common row. Quarter-pixel ties belong to the upper sample. Interpolate
     * the last device subpixel before that boundary to avoid a jump in motion.
     */
    constexpr double kRowStep  = 0.25;
    constexpr double kHalfStep = kRowStep * 0.5;
    constexpr double kSubpixel = 1.0 / 256.0;
    const double     nearest   = std::floor(point.y_ / kRowStep + 0.5) * kRowStep;
    const double     phase     = point.y_ - nearest;
    if (phase > kHalfStep - kSubpixel) {
        const double start  = std::min((kHalfStep - kSubpixel) * 0.5, budget);
        const double end    = std::min(kHalfStep * 0.5, budget);
        const double weight = (phase - (kHalfStep - kSubpixel)) / kSubpixel;
        point.y_ += (start + end) * weight - start;
    } else {
        point.y_ -= std::clamp(phase * 0.5, -budget, budget);
    }
    return point;
}

/**
 * @brief Tests whether a control lies within tolerance of the closed chord segment.
 * @param point Control point to test.
 * @param from Chord start.
 * @param to Chord end.
 * @param delta Chord displacement.
 * @param squared Squared length of the chord.
 * @param toleranceSquared Squared maximum point-to-segment distance.
 * @return True if the chord meets the error bound for this control.
 */
bool IsNearChord(
    Point  point,
    Point  from,
    Point  to,
    Point  delta,
    double squared,
    double toleranceSquared) noexcept {
    const double x          = point.x_ - from.x_;
    const double y          = point.y_ - from.y_;
    const double projection = x * delta.x_ + y * delta.y_;
    if (projection <= 0.0) {
        return x * x + y * y <= toleranceSquared;
    }
    if (projection >= squared) {
        const double endX = point.x_ - to.x_;
        const double endY = point.y_ - to.y_;
        return endX * endX + endY * endY <= toleranceSquared;
    }
    const double cross = x * delta.y_ - y * delta.x_;
    return cross * cross <= toleranceSquared * squared;
}

/**
 * @brief Bisects a straight segment.
 * @param first First endpoint.
 * @param second Second endpoint.
 * @return Midpoint.
 */
Point Midpoint(Point first, Point second) noexcept {
    return {(first.x_ + second.x_) * 0.5, (first.y_ + second.y_) * 0.5};
}

/**
 * @brief Flattens a cubic with recursive de Casteljau subdivision.
 * @param points Destination of accepted chord endpoints.
 * @param from Curve start.
 * @param first First control.
 * @param second Second control.
 * @param to Curve end.
 * @param toleranceSquared Maximum permitted squared control deviation.
 * @param depth Number of subdivisions on this branch.
 * @throws std::length_error If the subdivision limit is exhausted.
 */
void FlattenCubic(
    std::vector<Point>& points,
    Point               from,
    Point               first,
    Point               second,
    Point               to,
    double              toleranceSquared,
    int                 depth) {
    const Point  delta{to.x_ - from.x_, to.y_ - from.y_};
    const double squared = delta.x_ * delta.x_ + delta.y_ * delta.y_;
    if (IsNearChord(first, from, to, delta, squared, toleranceSquared) &&
        IsNearChord(second, from, to, delta, squared, toleranceSquared)) {
        points.push_back(to);
        return;
    }
    if (depth == 20) {
        Detail::Fail<std::length_error>("Picasso cubic exceeds subdivision limit");
    }

    /*
     * Split the control polygon at its midpoint and preserve contour order.
     */
    const Point a      = Midpoint(from, first);
    const Point b      = Midpoint(first, second);
    const Point c      = Midpoint(second, to);
    const Point d      = Midpoint(a, b);
    const Point e      = Midpoint(b, c);
    const Point middle = Midpoint(d, e);
    FlattenCubic(points, from, a, d, middle, toleranceSquared, depth + 1);
    FlattenCubic(points, middle, e, c, to, toleranceSquared, depth + 1);
}

/**
 * @brief Sample a short device-space curve at uniform parameter intervals.
 * @param points Contour already ending at the adjusted first endpoint.
 * @param from Adjusted first endpoint.
 * @param first First cubic control.
 * @param second Second cubic control.
 * @param to Adjusted final endpoint.
 * @param tolerance Remaining deviation budget after positioning the junctions.
 * @throws std::bad_alloc If the output contour cannot grow.
 * @throws std::length_error If adaptive subdivision reaches the recursion limit.
 */
void SampleCoverageCubic(
    std::vector<Point>& points,
    Point               from,
    Point               first,
    Point               second,
    Point               to,
    double              tolerance) {
    /*
     * Wang's bound for a cubic is 3/4 times the larger second difference
     * divided by the squared segment count. Keep long or nearly straight
     * curves on the adaptive walk to avoid excessive uniform subdivision.
     */
    const double ax       = from.x_ - 2 * first.x_ + second.x_;
    const double ay       = from.y_ - 2 * first.y_ + second.y_;
    const double bx       = first.x_ - 2 * second.x_ + to.x_;
    const double by       = first.y_ - 2 * second.y_ + to.y_;
    const double bend     = std::sqrt(std::max(ax * ax + ay * ay, bx * bx + by * by));
    const double estimate = std::sqrt(0.75 * bend / tolerance);
    if (estimate < 3 || estimate > 64) {
        FlattenCubic(points, from, first, second, to, tolerance * tolerance, 0);
        return;
    }

    /*
     * Keep the midpoint and evaluate the Bernstein basis with integer
     * numerators. Reflected sides then share parameter heights, including
     * when one side is traversed in reverse. Store the exact junction last.
     */
    const unsigned count   = (static_cast<unsigned>(std::ceil(estimate)) + 1u) & ~1u;
    const double   inverse = 1.0 / (count * count * count);
    const auto     start   = points.size();
    points.resize(start + count);
    for (unsigned i = 1; i < count; ++i) {
        const double u = count - i, v = i;
        const double a = u * u * u, b = 3 * u * u * v, c = 3 * u * v * v, d = v * v * v;
        points[start + i - 1] = {
            ((a * from.x_ + d * to.x_) + (b * first.x_ + c * second.x_)) * inverse,
            ((a * from.y_ + d * to.y_) + (b * first.y_ + c * second.y_)) * inverse};
    }
    points.back() = to;
}

}

/**
 * @brief Estimates initial point capacity using the cubic's maximum second difference.
 * @param commands Remaining commands beginning with the first segment of this contour.
 * @param from Current point.
 * @param tolerance Maximum control deviation in path units.
 * @return Bounded reservation hint independent of the final subdivision strategy.
 */
std::size_t EstimateContourPoints(
    std::span<const PathCommand> commands,
    Point                        from,
    double                       tolerance) noexcept {
    constexpr std::size_t kLimit = 1024;
    std::size_t           count  = 1;
    for (const auto& command : commands) {
        if (command.verb_ == PathVerb::MOVE || command.verb_ == PathVerb::CLOSE ||
            count >= kLimit) {
            break;
        }
        const auto p = command.CubicPoints(from);
        if (command.IsCurve()) {
            const double bend = std::max(
                {std::abs(from.x_ - 2 * p[0].x_ + p[1].x_),
                 std::abs(from.y_ - 2 * p[0].y_ + p[1].y_),
                 std::abs(p[0].x_ - 2 * p[1].x_ + p[2].x_),
                 std::abs(p[0].y_ - 2 * p[1].y_ + p[2].y_)});
            count +=
                static_cast<std::size_t>(std::min<double>(kLimit, 1 + std::sqrt(bend / tolerance)));
            from = p[2];
        } else {
            ++count;
            from = p[0];
        }
    }
    return std::min(count, kLimit);
}

/**
 * @brief Splits path verbs into continuous flattened polylines.
 * @param path Absolute path geometry.
 * @param tolerance Maximum cubic control deviation in path units.
 * @return Contours with explicit closure retained.
 */
std::vector<Contour> FlattenPath(const Path& path, double tolerance) {
    std::vector<Contour> contours;
    FlattenPath(path, tolerance, contours);
    return contours;
}

/**
 * @brief Restarts the previous contours and appends vertices in path traversal order.
 * @param path Absolute path geometry.
 * @param tolerance Maximum cubic control deviation in path units.
 * @param contours Storage available for reuse until the next draw.
 * @param sampling Coordinate treatment for this consumer. The dash grid requires aligned controls.
 * @throws std::invalid_argument If tolerance is nonfinite or below 1/65536.
 * @throws std::length_error If a curve exceeds the subdivision limit.
 * @throws std::bad_alloc If the contour storage cannot grow.
 */
void FlattenPath(
    const Path&           path,
    double                tolerance,
    std::vector<Contour>& contours,
    CurveSampling         sampling) {
    if (!std::isfinite(tolerance) || tolerance < 1.0 / 65536.0) {
        Detail::Fail<std::invalid_argument>("Picasso cubic tolerance out of range");
    }

    /*
     * Keep current and origin in source coordinates for degree elevation
     * and commands following Close. Only the output vertices are aligned.
     * Used counts live contours and budget limits their vertical correction.
     */
    Point       current{};
    const auto  commands = path.Commands();
    std::size_t used     = 0;
    double      budget   = 0.0;
    Point       origin{};

    /**
     * @brief Starts an independent contour, reusing its point array when possible.
     * @param next Index of the first segment following the initial point.
     */
    const auto begin = [&](std::size_t next) {
        if (used == contours.size()) {
            contours.emplace_back();
        }
        auto& contour   = contours[used++];
        contour.closed_ = false;
        auto& vertices  = contour.points_;
        vertices.clear();
        if (vertices.capacity() == 0) {
            vertices.reserve(EstimateContourPoints(commands.subspan(next), current, tolerance));
        }
        /*
         * Linear contours retain their exact positions, even in a compound
         * path with curved neighbors. A close also ends this contour.
         */
        if (sampling == CurveSampling::COVERAGE) {
            budget = 0.0;
            for (const auto& segment : commands.subspan(next)) {
                if (segment.verb_ == PathVerb::MOVE || segment.verb_ == PathVerb::CLOSE) {
                    break;
                }
                if (segment.IsCurve()) {
                    budget = std::min(tolerance * 0.5, tolerance - 1.0 / 65536.0);
                    break;
                }
            }
        }
        origin = current;
        vertices.push_back(budget > 0 ? AlignJunction(current, budget) : current);
    };
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const auto& command = commands[i];
        const auto  points  = command.CubicPoints(current);
        if (command.verb_ == PathVerb::MOVE) {
            current = points[0];
            begin(i + 1);
            continue;
        }
        if (command.verb_ == PathVerb::CLOSE) {
            auto& contour   = contours[used - 1];
            contour.closed_ = true;
            current         = origin;
            continue;
        }
        if (contours[used - 1].closed_) {
            begin(i);
        }
        auto& polyline = contours[used - 1].points_;
        if (command.verb_ == PathVerb::LINE) {
            current = points[0];
            polyline.push_back(budget > 0 ? AlignJunction(current, budget) : current);
            continue;
        }
        if (sampling == CurveSampling::DASH_GRID) {
            FlattenFixedCubic(
                [&](FixedPoint, FixedPoint end) {
                    polyline.push_back({end.x_ / 256.0, end.y_ / 256.0});
                },
                FixedPoint::FromDevice(current),
                FixedPoint::FromDevice(points[0]),
                FixedPoint::FromDevice(points[1]),
                FixedPoint::FromDevice(points[2]),
                tolerance * tolerance * 65536.0,
                0);
        } else if (budget > 0) {
            /*
             * Bernstein weights are nonnegative and sum to one. Holding
             * the controls fixed bounds displacement by the larger endpoint
             * shift, leaving the rest of the tolerance for subdivision.
             */
            const Point  from = polyline.back();
            const Point  end  = AlignJunction(points[2], budget);
            const double shift =
                std::max(std::abs(from.y_ - current.y_), std::abs(end.y_ - points[2].y_));
            const double remaining = tolerance - shift;
            SampleCoverageCubic(polyline, from, points[0], points[1], end, remaining);
        } else {
            FlattenCubic(
                polyline, current, points[0], points[1], points[2], tolerance * tolerance, 0);
        }
        current = sampling == CurveSampling::DASH_GRID ? polyline.back() : points[2];
    }
    contours.resize(used);
}

}

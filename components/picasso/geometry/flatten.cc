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

}

/**
 * @brief Estimates initial point capacity using the cubic's maximum second difference.
 * @param commands Remaining commands beginning with the first segment of this contour.
 * @param from Current point.
 * @param tolerance Maximum control deviation in path units.
 * @return Bounded reservation hint. Actual subdivision still uses the original chord test.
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
        const auto& p = command.points_;
        if (command.verb_ == PathVerb::CUBIC) {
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
 * @param fixedCubics Whether the original control points lie exactly on the dash grid.
 */
void FlattenPath(
    const Path&           path,
    double                tolerance,
    std::vector<Contour>& contours,
    bool                  fixedCubics) {
    if (!std::isfinite(tolerance) || tolerance < 1.0 / 65536.0) {
        Detail::Fail<std::invalid_argument>("Picasso cubic tolerance out of range");
    }

    /*
     * A command after Close starts at the closed contour's first point.
     */
    Point       current{};
    const auto  commands = path.Commands();
    std::size_t used     = 0;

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
        vertices.push_back(current);
    };
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const auto& command = commands[i];
        const auto& points  = command.points_;
        if (command.verb_ == PathVerb::MOVE) {
            current = points[0];
            begin(i + 1);
            continue;
        }
        if (command.verb_ == PathVerb::CLOSE) {
            auto& contour   = contours[used - 1];
            contour.closed_ = true;
            current         = contour.points_.front();
            continue;
        }
        if (contours[used - 1].closed_) {
            begin(i);
        }
        auto& polyline = contours[used - 1].points_;
        if (command.verb_ == PathVerb::LINE) {
            polyline.push_back(points[0]);
        } else if (fixedCubics) {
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
        } else {
            FlattenCubic(
                polyline, current, points[0], points[1], points[2], tolerance * tolerance, 0);
        }
        current = polyline.back();
    }
    contours.resize(used);
}

}

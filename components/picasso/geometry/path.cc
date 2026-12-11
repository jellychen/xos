/**
 * @file path.cc
 * @brief Absolute path construction and coordinate validation.
 */

#include "path.h"
#include "../core/failure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Checks coordinates before inserting geometry into the evaluator.
 * @param point Candidate point in path units.
 * @throws std::invalid_argument If a coordinate is nonfinite or out of range.
 */
void ValidatePoint(Point point) {
    /*
     * Bound arithmetic used in edge intersections and pixel conversions.
     */
    constexpr double kLimit = 1048576.0;
    if (!(std::abs(point.x_) <= kLimit && std::abs(point.y_) <= kLimit)) {
        Detail::Fail<std::invalid_argument>("Picasso path coordinate out of range");
    }
}

}

/**
 * @brief Starts a new contour.
 * @param point Origin in path units.
 */
void Path::MoveTo(Point point) {
    ValidatePoint(point);
    subdivision_.reset();
    commands_.push_back({PathVerb::MOVE, {point}});
}

/**
 * @brief Extends a contour, or starts a contour when the sequence is empty.
 * @param point Endpoint in path units.
 */
void Path::LineTo(Point point) {
    ValidatePoint(point);
    subdivision_.reset();
    commands_.push_back({commands_.empty() ? PathVerb::MOVE : PathVerb::LINE, {point}});
}

/**
 * @brief Adds a cubic with an implicit starting point.
 * @param control1 First control point.
 * @param control2 Second control point.
 * @param end Curve endpoint.
 */
void Path::CubicTo(Point control1, Point control2, Point end) {
    ValidatePoint(control1);
    ValidatePoint(control2);
    subdivision_.reset();
    ValidatePoint(end);
    if (commands_.empty()) {
        commands_.reserve(2);
        commands_.push_back({PathVerb::MOVE, {control1}});
    }
    commands_.push_back({
        PathVerb::CUBIC, {control1, control2, end}
    });
}

/**
 * @brief Elevates a quadratic to an exactly equivalent cubic.
 * @param control Quadratic control point.
 * @param end Curve endpoint.
 */
void Path::QuadraticTo(Point control, Point end) {
    ValidatePoint(control);
    ValidatePoint(end);

    /*
     * A closed contour retains its origin. Other trailing verbs carry the
     * current point in position zero for a move or line, and two for a cubic.
     */
    Point from = control;
    if (!commands_.empty()) {
        const auto& last = commands_.back();
        if (last.verb_ == PathVerb::CLOSE) {
            for (auto command = commands_.rbegin(); command != commands_.rend(); ++command) {
                if (command->verb_ == PathVerb::MOVE) {
                    from = command->points_[0];
                    break;
                }
            }
        } else {
            from = last.points_[last.verb_ == PathVerb::CUBIC ? 2 : 0];
        }
    }

    constexpr double kWeight = 2.0 / 3.0;
    CubicTo(
        {std::lerp(from.x_, control.x_, kWeight), std::lerp(from.y_, control.y_, kWeight)},
        {std::lerp(end.x_, control.x_, kWeight), std::lerp(end.y_, control.y_, kWeight)},
        end);
}

/**
 * @brief Builds a circular arc from cubic segments no larger than a quarter turn.
 * @param center Circle center.
 * @param radius Circle radius.
 * @param start Starting angle in radians.
 * @param sweep Signed angular extent in radians.
 */
void Path::Arc(Point center, double radius, double start, double sweep) {
    constexpr double kFullTurn    = 2.0 * std::numbers::pi;
    constexpr double kQuarterTurn = 0.5 * std::numbers::pi;
    ValidatePoint(center);
    if (!(radius >= 0.0) || !std::isfinite(radius) || !std::isfinite(start) ||
        !(std::abs(sweep) <= kFullTurn)) {
        Detail::Fail<std::invalid_argument>("Picasso circular arc parameters out of range");
    }

    /*
     * Reduce the starting angle before computing nearby endpoints. Stage the
     * commands so an invalid approximation leaves the current path untouched.
     */
    start = std::remainder(start, kFullTurn);
    const Point origin{center.x_ + radius * std::cos(start), center.y_ + radius * std::sin(start)};
    Path        arc;
    arc.MoveTo(origin);
    const int count = static_cast<int>(std::ceil(std::abs(sweep) / kQuarterTurn));
    if (count > 0 && radius > 0.0) {
        const double step   = sweep / count;
        const double handle = radius * (4.0 / 3.0) * std::tan(step * 0.25);
        Point        from   = origin;
        for (int index = 0; index < count; ++index) {
            const double a = start + index * step;
            const double b = start + (index + 1) * step;
            const Point  end =
                index + 1 == count && std::abs(sweep) == kFullTurn
                     ? origin
                     : Point{center.x_ + radius * std::cos(b), center.y_ + radius * std::sin(b)};
            arc.CubicTo(
                {from.x_ - handle * std::sin(a), from.y_ + handle * std::cos(a)},
                {end.x_ + handle * std::sin(b), end.y_ - handle * std::cos(b)},
                end);
            from = end;
        }
    }
    if (!commands_.empty()) {
        arc.commands_.front().verb_ = PathVerb::LINE;
    }
    Append(arc);
}

/**
 * @brief Appends a validated command stream while handling overlap with this path.
 * @param path Geometry supplying the appended commands.
 */
void Path::Append(const Path& path) {
    subdivision_.reset();
    if (this == &path) {
        const Path copy(path);
        commands_.insert(commands_.end(), copy.commands_.begin(), copy.commands_.end());
    } else {
        commands_.insert(commands_.end(), path.commands_.begin(), path.commands_.end());
    }
}

/**
 * @brief Records the contour closure when a current point exists.
 */
void Path::Close() {
    if (!commands_.empty() && commands_.back().verb_ != PathVerb::CLOSE) {
        subdivision_.reset();
        commands_.push_back({PathVerb::CLOSE, {}});
    }
}

/**
 * @brief Validates a closed contour and appends its commands using reserved storage.
 * @param vertices Ordered endpoints, possibly borrowed from an existing command.
 */
void Path::AddPolygon(std::span<const Point> vertices) {
    if (vertices.empty()) {
        return;
    }
    /*
     * A caller may pass the points of an existing command in this path. That
     * subarray has at most three points and must survive any vector reallocation.
     */
    std::array<Point, 3>         borrowed;
    const std::less<const void*> before;
    if (!commands_.empty() && !before(vertices.data(), commands_.data()) &&
        before(vertices.data(), commands_.data() + commands_.size())) {
        std::copy(vertices.begin(), vertices.end(), borrowed.begin());
        vertices = std::span<const Point>(borrowed).first(vertices.size());
    }
    for (const Point point : vertices) {
        ValidatePoint(point);
    }
    if (vertices.size() >= commands_.max_size() - commands_.size()) {
        Detail::Fail<std::length_error>("Picasso polygon exceeds command capacity");
    }
    const auto begin = commands_.size();
    const auto count = begin + vertices.size() + 1;
    if (begin == 0) {
        commands_.reserve(count);
    }
    commands_.resize(count, {PathVerb::LINE, {}});
    subdivision_.reset();
    commands_[begin].verb_ = PathVerb::MOVE;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        commands_[begin + i].points_[0] = vertices[i];
    }
    commands_.back().verb_ = PathVerb::CLOSE;
}

/**
 * @brief Appends all rectangle commands as a single validated operation.
 * @param origin First corner in path units.
 * @param width Signed extent on the x axis.
 * @param height Signed extent on the y axis.
 */
void Path::AddRectangle(Point origin, double width, double height) {
    /*
     * Check the two opposite corners before changing the command stream.
     */
    const Point opposite{origin.x_ + width, origin.y_ + height};
    ValidatePoint(origin);
    ValidatePoint(opposite);
    const std::array<PathCommand, 5> rectangle{
        {
         {PathVerb::MOVE, {origin}},
         {PathVerb::LINE, {Point{opposite.x_, origin.y_}}},
         {PathVerb::LINE, {opposite}},
         {PathVerb::LINE, {Point{origin.x_, opposite.y_}}},
         {PathVerb::CLOSE, {}},
         }
    };
    subdivision_.reset();
    commands_.insert(commands_.end(), rectangle.begin(), rectangle.end());
}

/**
 * @brief Clears all retained commands.
 */
void Path::Clear() noexcept {
    subdivision_.reset();
    commands_.clear();
}

/**
 * @brief Accesses the geometry without copying it.
 * @return A view valid while the command storage is unchanged.
 */
std::span<const PathCommand> Path::Commands() const noexcept {
    return commands_;
}

}

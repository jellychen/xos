/**
 * @file curve-clip.cc
 * @brief Clips a convex Bézier boundary by splitting its original curves at rectangle edges.
 */

#include "curve-clip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <vector>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief One boundary segment from the original or clipped contour.
 */
struct Segment {
    /**
     * @brief Segment starting point.
     */
    Point start_;

    /**
     * @brief First cubic control, ignored for a line.
     */
    Point first_;

    /**
     * @brief Second cubic control, ignored for a line.
     */
    Point second_;

    /**
     * @brief Segment ending point.
     */
    Point end_;

    /**
     * @brief Whether the segment is a cubic Bézier.
     */
    bool cubic_;
};

/**
 * @brief Compares exact points in the common source coordinate system.
 * @param a First point.
 * @param b Second point.
 * @return Whether the two coordinates agree.
 */
bool Equal(Point a, Point b) noexcept {
    return a.x_ == b.x_ && a.y_ == b.y_;
}

/**
 * @brief Interpolates two points in path units.
 * @param a Initial point.
 * @param b Final point.
 * @param t Parameter from zero to one.
 * @return Interpolated point.
 */
Point Lerp(Point a, Point b, double t) noexcept {
    return {std::lerp(a.x_, b.x_, t), std::lerp(a.y_, b.y_, t)};
}

/**
 * @brief Splits a line or cubic without changing its traced curve.
 * @param segment Original segment.
 * @param t Split parameter in [0, 1].
 * @return Left and right segments parameterized independently.
 */
std::pair<Segment, Segment> Split(const Segment& segment, double t) noexcept {
    if (!segment.cubic_) {
        const auto at = Lerp(segment.start_, segment.end_, t);
        return {
            {segment.start_, {}, {},           at, false},
            {            at, {}, {}, segment.end_, false}
        };
    }
    const auto a  = Lerp(segment.start_, segment.first_, t);
    const auto b  = Lerp(segment.first_, segment.second_, t);
    const auto c  = Lerp(segment.second_, segment.end_, t);
    const auto d  = Lerp(a, b, t);
    const auto e  = Lerp(b, c, t);
    const auto at = Lerp(d, e, t);
    return {
        {segment.start_, a, d,           at, true},
        {            at, e, c, segment.end_, true}
    };
}

/**
 * @brief Returns a cubic or line restricted to the requested parameter interval.
 * @param segment Original untrimmed segment.
 * @param begin Start parameter.
 * @param end End parameter, strictly greater than begin.
 * @return Subsegment with the original curve's endpoints at the new parameters.
 */
Segment Trim(const Segment& segment, double begin, double end) noexcept {
    const auto first  = end == 1.0 ? segment : Split(segment, end).first;
    auto       result = begin == 0.0 ? first : Split(first, begin / end).second;
    /*
     * Adjacent fragments share endpoints evaluated from the same original
     * segment and parameter, regardless of how each fragment was trimmed.
     */
    if (begin != 0.0) {
        result.start_ = Split(segment, begin).first.end_;
    }
    return result;
}

/**
 * @brief Reads one coordinate of a point for the current half-plane.
 * @param point Source point.
 * @param horizontal Whether to use the x axis.
 * @return Coordinate along the chosen axis.
 */
double Axis(Point point, bool horizontal) noexcept {
    return horizontal ? point.x_ : point.y_;
}

/**
 * @brief Inserts interior derivative roots to partition a cubic into monotone pieces.
 * @param segment Original cubic or line segment.
 * @param horizontal Whether to test the x or y axis.
 * @param parts Output array for the endpoints and up to two roots.
 * @return Number of distinct sorted parameters.
 */
std::size_t
MonotoneParts(const Segment& segment, bool horizontal, std::array<double, 4>& parts) noexcept {
    parts[0]          = 0.0;
    std::size_t count = 1;
    if (segment.cubic_) {
        const double d0 = Axis(segment.first_, horizontal) - Axis(segment.start_, horizontal);
        const double d1 = Axis(segment.second_, horizontal) - Axis(segment.first_, horizontal);
        const double d2 = Axis(segment.end_, horizontal) - Axis(segment.second_, horizontal);
        const double a  = d0 - 2.0 * d1 + d2;
        const double b  = 2.0 * (d1 - d0);
        const double c  = d0;

        /**
         * @brief Retains finite roots strictly inside the original segment.
         * @param t Candidate derivative root.
         */
        const auto add = [&](double t) {
            if (t > 0.0 && t < 1.0) {
                parts[count++] = t;
            }
        };
        if (a == 0.0) {
            if (b != 0.0) {
                add(-c / b);
            }
        } else {
            const double discriminant = std::fma(-4.0 * a, c, b * b);
            if (discriminant >= 0.0) {
                const double q = -0.5 * (b + std::copysign(std::sqrt(discriminant), b));
                if (q != 0.0) {
                    add(q / a);
                    add(c / q);
                }
            }
        }
    }
    parts[count++] = 1.0;
    std::sort(parts.begin(), parts.begin() + count);
    return static_cast<std::size_t>(
        std::unique(parts.begin(), parts.begin() + count) - parts.begin());
}

/**
 * @brief Confirms that a contour's control polygon is convex and does not repeat a vertex.
 * @param segments Candidate contour segments.
 * @return True when every boundary edge supports the same convex polygon.
 */
bool IsConvex(const std::vector<Segment>& segments) {
    std::vector<Point> polygon;
    polygon.reserve(segments.size() * 3);
    for (const auto& segment : segments) {
        polygon.push_back(segment.start_);
        if (segment.cubic_) {
            polygon.push_back(segment.first_);
            polygon.push_back(segment.second_);
        }
    }
    polygon.erase(std::unique(polygon.begin(), polygon.end(), Equal), polygon.end());
    if (polygon.size() > 1 && Equal(polygon.front(), polygon.back())) {
        polygon.pop_back();
    }

    /*
     * A supporting half-plane test rejects both reflex corners and star
     * polygons. The bound keeps the proof inexpensive for UI primitives.
     */
    if (polygon.size() < 3 || polygon.size() > 64) {
        return false;
    }
    int direction = 0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto start = polygon[i];
        const auto end   = polygon[(i + 1) % polygon.size()];
        for (std::size_t j = 0; j < polygon.size(); ++j) {
            const auto point = polygon[j];
            if (i == j || (i + 1) % polygon.size() == j) {
                continue;
            }
            if (Equal(start, point)) {
                return false;
            }
            const double cross = (end.x_ - start.x_) * (point.y_ - start.y_) -
                                 (end.y_ - start.y_) * (point.x_ - start.x_);
            if (cross != 0.0) {
                const int side = cross > 0.0 ? 1 : -1;
                if (direction != 0 && direction != side) {
                    return false;
                }
                direction = side;
            }
        }
    }
    return direction != 0;
}

/**
 * @brief Reads one contour with its original line and cubic segments.
 * @param path Input path to inspect.
 * @return The closed boundary, or empty storage when the shape is unsupported.
 */
std::vector<Segment> ReadContour(const Path& path) {
    const auto commands = path.Commands();
    if (commands.empty() || commands.size() > 24 || commands.front().verb_ != PathVerb::MOVE) {
        return {};
    }
    std::vector<Segment> segments;
    segments.reserve(commands.size());
    const auto origin   = commands.front().points_[0];
    auto       current  = origin;
    bool       hasCurve = false;
    for (std::size_t i = 1; i < commands.size(); ++i) {
        const auto& command = commands[i];
        const auto& points  = command.points_;
        if (command.verb_ == PathVerb::MOVE ||
            (command.verb_ == PathVerb::CLOSE && i + 1 != commands.size())) {
            return {};
        }
        if (command.verb_ == PathVerb::CUBIC) {
            segments.push_back({current, points[0], points[1], points[2], true});
            current  = points[2];
            hasCurve = true;
        } else if (command.verb_ == PathVerb::LINE && !Equal(current, points[0])) {
            segments.push_back({current, {}, {}, points[0], false});
            current = points[0];
        }
    }
    if (!Equal(current, origin)) {
        segments.push_back({current, {}, {}, origin, false});
    }
    if (!hasCurve || !IsConvex(segments)) {
        return {};
    }
    return segments;
}

/**
 * @brief Retains one side of an axis-aligned line and closes across the cut.
 * @param contour Closed candidate boundary.
 * @param horizontal Whether the clip compares x coordinates.
 * @param edge Position of the clipping line.
 * @param keepGreater Whether the retained half-plane has larger coordinates.
 * @return True if the result localized to one contour, including an empty contour.
 */
bool ClipHalfPlane(std::vector<Segment>& contour, bool horizontal, double edge, bool keepGreater) {
    /*
     * A Bézier stays inside its control hull. An inactive clip plane can
     * preserve the original contour storage and skip all intersection work.
     */
    const auto inside = [&](Point p) {
        return keepGreater ? Axis(p, horizontal) >= edge : Axis(p, horizontal) <= edge;
    };
    if (std::ranges::all_of(contour, [&](const Segment& s) {
            return inside(s.start_) && (!s.cubic_ || (inside(s.first_) && inside(s.second_)));
        })) {
        return true;
    }
    std::vector<Segment> kept;
    kept.reserve(contour.size() + 2);
    for (const auto& segment : contour) {
        /**
         * @brief Samples the signed inside distance from the clipping line.
         * @param t Curve parameter in [0, 1].
         * @return Nonnegative inside the clipped half-plane.
         */
        const auto distance = [&](double t) {
            const Point  point = t == 0.0   ? segment.start_
                                 : t == 1.0 ? segment.end_
                                            : Split(segment, t).first.end_;
            const double value = Axis(point, horizontal) - edge;
            return keepGreater ? value : -value;
        };
        const double startDistance = distance(0.0);
        const double endDistance   = distance(1.0);
        const double first         = segment.cubic_ ? Axis(segment.first_, horizontal) - edge : 0.0;
        const double second = segment.cubic_ ? Axis(segment.second_, horizontal) - edge : 0.0;
        const double firstDistance  = keepGreater ? first : -first;
        const double secondDistance = keepGreater ? second : -second;
        if (std::min({startDistance, endDistance, firstDistance, secondDistance}) >= 0.0) {
            kept.push_back(segment);
            continue;
        }
        if (startDistance < 0.0 && endDistance < 0.0 &&
            (!segment.cubic_ || (firstDistance < 0.0 && secondDistance < 0.0))) {
            continue;
        }

        std::array<double, 4> parts{};
        const auto            count = MonotoneParts(segment, horizontal, parts);
        for (std::size_t i = 1; i < count; ++i) {
            double     begin = parts[i - 1];
            double     end   = parts[i];
            const bool left  = distance(begin) >= 0.0;
            const bool right = distance(end) >= 0.0;
            if (!left && !right) {
                continue;
            }
            if (left != right) {
                /*
                 * Each interval is monotone along this axis. Locate the
                 * intersection without replacing the retained curve by a chord.
                 */
                if (segment.cubic_) {
                    double       lo = begin;
                    double       hi = end;
                    double       t  = std::midpoint(lo, hi);
                    const double a  = Axis(segment.start_, horizontal);
                    const double b  = Axis(segment.first_, horizontal);
                    const double c  = Axis(segment.second_, horizontal);
                    const double d  = Axis(segment.end_, horizontal);
                    /*
                     * The last two de Casteljau points also give the derivative.
                     * Newton proposals stay inside the sign bracket. Near flat roots,
                     * bisection retains the original full double-precision resolution.
                     */
                    for (int iteration = 0; iteration < 60 && t > lo && t < hi; ++iteration) {
                        const double bc       = std::lerp(b, c, t);
                        const double p        = std::lerp(std::lerp(a, b, t), bc, t);
                        const double q        = std::lerp(bc, std::lerp(c, d, t), t);
                        const double residual = std::lerp(p, q, t) - edge;
                        if (residual == 0) {
                            lo = hi = t;
                            break;
                        }
                        if ((keepGreater ? residual >= 0 : residual <= 0) == left) {
                            lo = t;
                        } else {
                            hi = t;
                        }
                        if (iteration < 8 && p != q) {
                            const double proposal = t - residual / (3 * (q - p));
                            if (proposal > lo && proposal < hi) {
                                t = proposal;
                                continue;
                            }
                        }
                        t = std::midpoint(lo, hi);
                    }
                    if (left) {
                        end = lo;
                    } else {
                        begin = hi;
                    }
                } else {
                    const double at = startDistance / (startDistance - endDistance);
                    if (left) {
                        end = at;
                    } else {
                        begin = at;
                    }
                }
            }
            if (end > begin) {
                auto piece = Trim(segment, begin, end);
                if (!left) {
                    (horizontal ? piece.start_.x_ : piece.start_.y_) = edge;
                }
                if (!right) {
                    (horizontal ? piece.end_.x_ : piece.end_.y_) = edge;
                }
                kept.push_back(piece);
            }
        }
    }

    /*
     * The two ends of a convex contour's surviving chain can be joined by a
     * single clip-edge segment. Reject additional gaps rather than guessing
     * how to connect touching or numerically ambiguous configurations.
     */
    std::size_t gaps = 0;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const Point end  = kept[i].end_;
        const Point next = kept[(i + 1) % kept.size()].start_;
        if (!Equal(end, next)) {
            if (++gaps > 1 || Axis(end, horizontal) != edge || Axis(next, horizontal) != edge) {
                return false;
            }
        }
    }
    contour = std::move(kept);
    if (gaps != 0) {
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const auto end  = contour[i].end_;
            const auto next = contour[(i + 1) % contour.size()].start_;
            if (!Equal(end, next)) {
                contour.insert(contour.begin() + i + 1, {end, {}, {}, next, false});
                break;
            }
        }
    }
    return true;
}

}

/**
 * @brief Preserves Bézier segments when clipping can be resolved as a single convex contour.
 * @param source Input curve.
 * @param rectangle Half-plane boundaries of the axis-aligned rectangle.
 * @return Winding contour or an empty optional if general path topology is needed.
 */
std::optional<Path> ClipConvexCurve(const Path& source, const Trapezoid& rectangle) {
    auto contour = ReadContour(source);
    if (contour.empty()) {
        return std::nullopt;
    }
    if (!(rectangle.top_left_ < rectangle.top_right_ && rectangle.top_ < rectangle.bottom_)) {
        return Path{};
    }

    if (!ClipHalfPlane(contour, true, rectangle.top_left_, true) ||
        !ClipHalfPlane(contour, true, rectangle.top_right_, false) ||
        !ClipHalfPlane(contour, false, rectangle.top_, true) ||
        !ClipHalfPlane(contour, false, rectangle.bottom_, false)) {
        return std::nullopt;
    }
    Path result;
    if (contour.empty()) {
        return result;
    }
    result.ReserveCommands(contour.size() + 2);
    result.MoveTo(contour.front().start_);
    for (const auto& segment : contour) {
        if (segment.cubic_) {
            result.CubicTo(segment.first_, segment.second_, segment.end_);
        } else {
            result.LineTo(segment.end_);
        }
    }
    result.Close();
    return result;
}

}

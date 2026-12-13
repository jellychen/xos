/**
 * @file binary-rasterizer.cc
 * @brief Fixed-point edge walking for binary path and region coverage.
 */

#include "binary-rasterizer.h"

#include "coverage-workspace.h"
#include "curve-segment.h"
#include "flatten.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Quantize an endpoint once, before computing a slope or a curve difference.
 * @param value Validated device coordinate in pixels.
 * @return Signed coordinate in units of 1/64 pixel.
 */
int Subpixel(double value) noexcept {
    return static_cast<int>(static_cast<float>(value) * 64);
}

/**
 * @brief Derive a power-of-two subdivision from the displacement of the control polygon.
 * @param dx Nonnegative horizontal error bound in subpixels.
 * @param dy Nonnegative vertical error bound in subpixels.
 * @param cubic Select the cubic error metric and its additional subdivision.
 * @return Base-two logarithm of a segment count between two and sixty-four.
 */
unsigned CurveShift(unsigned dx, unsigned dy, bool cubic) noexcept {
    const auto distance = std::max(dx, dy) + std::min(dx, dy) / 2;
    const auto units    = cubic ? (distance + 16) >> 5 : (distance + 4) >> 3;
    return std::clamp<unsigned>(std::bit_width(units) / 2 + unsigned(cubic), 1, 6);
}

/**
 * @brief Evaluate the deviations at one third and two thirds of a cubic.
 * @param a Start coordinate in subpixels.
 * @param b First control coordinate.
 * @param c Second control coordinate.
 * @param d End coordinate.
 * @return Largest absolute deviation from either interior control.
 */
unsigned CubicDeviation(std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d) noexcept {
    /*
     * Approximate the Bernstein denominator 27 by multiplying by 19/512.
     * Widen before multiplying so large offscreen controls stay representable.
     */
    const auto first  = (19 * (8 * (a - b) + 6 * (c - b) + d - b)) >> 9;
    const auto second = (19 * (8 * (d - c) + 6 * (b - c) + a - c)) >> 9;
    return static_cast<unsigned>(std::max(std::abs(first), std::abs(second)));
}

/**
 * @brief Interpolate device controls on the binary rasterizer's single-precision grid.
 * @param a First control point.
 * @param b Second control point.
 * @param t Interior subdivision parameter.
 * @return Interpolated control with each operation rounded before the next subdivision.
 */
Point Interpolate(Point a, Point b, float t) noexcept {
    const float x = float(a.x_), y = float(a.y_);
    return {x + (float(b.x_) - x) * t, y + (float(b.y_) - y) * t};
}

/**
 * @brief Solve a quadratic on the open unit interval using a stable root pair.
 * @param quadratic Coefficient of the squared parameter.
 * @param linear Coefficient of the parameter.
 * @param constant Value at zero.
 * @param roots Distinct interior solutions in ascending order.
 * @return Number of solutions written.
 */
unsigned
UnitRoots(float quadratic, float linear, float constant, std::array<float, 2>& roots) noexcept {
    unsigned count = 0;
    /**
     * @brief Keep only interior parameters, avoiding duplicate cuts at a double root.
     * @details The numerator and denominator describe one candidate root.
     */
    const auto insert = [&](float numerator, float denominator) {
        if (denominator != 0) {
            const float t = numerator / denominator;
            if (t > 0 && t < 1 && (!count || t != roots[0])) {
                roots[count++] = t;
            }
        }
    };
    if (!quadratic) {
        insert(-constant, linear);
    } else {
        /*
         * Keep the discriminant wide near a double root. Obtain the smaller
         * root through the product of the roots to avoid cancellation.
         */
        const double discriminant = double(linear) * linear - 4.0 * quadratic * constant;
        if (discriminant >= 0) {
            const float magnitude = float(std::sqrt(discriminant));
            const float q         = -.5f * (linear + (linear < 0 ? -magnitude : magnitude));
            insert(q, quadratic);
            insert(constant, q);
        }
    }
    if (count == 2 && roots[0] > roots[1]) {
        std::swap(roots[0], roots[1]);
    }
    return count;
}

/**
 * @brief Increment one polynomial coordinate without evaluating powers per chord.
 */
struct CurveStep {
    /**
     * @brief Current position with sixteen fractional bits.
     */
    std::int64_t position_;

    /**
     * @brief Scaled first forward difference.
     */
    std::int64_t delta_;

    /**
     * @brief Scaled change in the first difference.
     */
    std::int64_t acceleration_;

    /**
     * @brief Constant cubic change in the second difference.
     */
    std::int64_t jerk_;

    /**
     * @brief Initialize the quadratic recurrence from a quadratic Bernstein polynomial.
     * @param a Initial coordinate in subpixels.
     * @param b Control coordinate.
     * @param c Final coordinate.
     * @param shift Logarithm of the number of chords.
     * @return Recurrence at parameter zero.
     */
    static CurveStep
    Quadratic(std::int64_t a, std::int64_t b, std::int64_t c, unsigned shift) noexcept {
        const auto bend = (a - 2 * b + c) * 512;
        return {a * 1024, (b - a) * 1024 + (bend >> shift), bend >> (shift - 1), 0};
    }

    /**
     * @brief Initialize the cubic recurrence for a uniform parameter step.
     * @param a Initial coordinate in subpixels.
     * @param b First control coordinate.
     * @param c Second control coordinate.
     * @param d Final coordinate.
     * @param shift Logarithm of the number of chords.
     * @return Recurrence at parameter zero.
     */
    static CurveStep
    Cubic(std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d, unsigned shift) noexcept {
        const auto scale     = 1 << std::max(6u, 10 - shift);
        const auto linear    = 3 * (b - a) * scale;
        const auto quadratic = 3 * (a - 2 * b + c) * scale;
        const auto cubic     = (d - a + 3 * (b - c)) * scale;
        const auto jerk      = (3 * cubic) >> (shift - 1);
        return {
            a * 1024,
            linear + (quadratic >> shift) + (cubic >> (shift * 2)),
            2 * quadratic + jerk,
            jerk};
    }

    /**
     * @brief Advance the polynomial by one chord.
     * @param positionShift Fractional bits to discard when advancing position.
     * @param deltaShift Fractional bits to discard when advancing the first difference.
     * @return Vertex coordinate in subpixels for the line walker.
     */
    int Next(unsigned positionShift, unsigned deltaShift) noexcept {
        position_ += delta_ >> positionShift;
        delta_ += acceleration_ >> deltaShift;
        acceleration_ += jerk_;
        return static_cast<int>(position_ >> 10);
    }
};

/**
 * @brief Determine whether the control hull can reach a pixel outside the clip.
 * @param path Device-space geometry.
 * @param clip Visible integer bounds.
 * @return True when the edges must be clipped before subdivision.
 */
bool NeedsClipping(const Path& path, RasterBounds clip) noexcept {
    /*
     * Leave a safety margin of one and a half subpixels around the
     * half-pixel rounding boundary for accumulated slope error.
     */
    constexpr double kMargin = 0.5 - 1.5 / 64;
    for (const auto& command : path.Commands()) {
        for (std::size_t i = 0; i < command.PointCount(); ++i) {
            const auto p = command.points_[i];
            if (float(p.x_) <= clip.left_ - kMargin || float(p.x_) >= clip.right_ + kMargin ||
                float(p.y_) <= clip.top_ - kMargin || float(p.y_) >= clip.bottom_ + kMargin) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Swap coordinates to reuse vertical subdivision for horizontal extrema.
 * @param p Device or transposed coordinate pair.
 * @return Pair with its axes exchanged.
 */
Point Transpose(Point p) noexcept {
    return {p.y_, p.x_};
}

/**
 * @brief Trim a monotone cubic at a strictly interior level of its increasing axis.
 * @param curve Control polygon ordered by the clipping axis.
 * @param horizontal Whether the level is an x coordinate.
 * @param level Device-space clip boundary.
 * @param suffix Keep the part following the crossing when true.
 */
void TrimCubic(Bezier::Segment& curve, bool horizontal, double level, bool suffix) noexcept {
    const double a = Bezier::Axis(curve.start_, horizontal);
    const double b = Bezier::Axis(curve.first_, horizontal);
    const double c = Bezier::Axis(curve.second_, horizontal);
    const double d = Bezier::Axis(curve.end_, horizontal);
    /*
     * Newton iteration normally converges within a few steps. Keep a
     * bracket for flat tangents and almost coincident endpoints.
     */
    double low = 0, high = 1, t = (level - a) / (d - a);
    for (unsigned i = 0; i < 40; ++i) {
        const double ab = std::lerp(a, b, t), bc = std::lerp(b, c, t), cd = std::lerp(c, d, t);
        const double left = std::lerp(ab, bc, t), right = std::lerp(bc, cd, t);
        const double error = std::lerp(left, right, t) - level;
        if (!error) {
            break;
        }
        if (error < 0) {
            low = t;
        } else {
            high = t;
        }
        const double slope     = 3 * (right - left);
        const double candidate = slope > 0 ? t - error / slope : -1;
        if (candidate == t) {
            break;
        }
        t = candidate > low && candidate < high ? candidate : (low + high) * .5;
    }
    const auto pieces = Bezier::Split(curve, t);
    curve             = suffix ? pieces.second : pieces.first;
    /*
     * Pin the shared crossing and its adjacent control so a second cut
     * cannot inadvertently move a finished endpoint outside the viewport.
     */
    Point& point                       = suffix ? curve.start_ : curve.end_;
    Point& handle                      = suffix ? curve.first_ : curve.second_;
    (horizontal ? point.x_ : point.y_) = level;
    auto& axis                         = horizontal ? handle.x_ : handle.y_;
    axis                               = suffix ? std::max(level, axis) : std::min(level, axis);
    for (auto* p : {&curve.start_, &curve.first_, &curve.second_, &curve.end_}) {
        *p = {float(p->x_), float(p->y_)};
    }
}

/**
 * @brief Trim a quadratic along its increasing axis while preserving its degree.
 * @param start Endpoint at parameter zero.
 * @param control Single interior control.
 * @param end Endpoint at parameter one.
 * @param horizontal Whether to intersect a vertical boundary.
 * @param level Device-space boundary coordinate strictly between the endpoints.
 * @param suffix Retain the piece following the intersection.
 */
void TrimQuadratic(
    Point& start,
    Point& control,
    Point& end,
    bool   horizontal,
    float  level,
    bool   suffix) noexcept {
    const float          a = float(Bezier::Axis(start, horizontal));
    const float          b = float(Bezier::Axis(control, horizontal));
    const float          c = float(Bezier::Axis(end, horizontal));
    std::array<float, 2> roots;
    auto&                endpoint = suffix ? start : end;
    if (UnitRoots(a - b - b + c, 2 * (b - a), a - level, roots)) {
        const auto left  = Interpolate(start, control, roots[0]);
        const auto right = Interpolate(control, end, roots[0]);
        endpoint         = Interpolate(left, right, roots[0]);
        control          = suffix ? right : left;
    }
    /*
     * Rounding can place an intersection exactly at a parameter endpoint.
     * Pin both coordinates along the clipping axis to keep the piece monotone.
     */
    (horizontal ? endpoint.x_ : endpoint.y_) = level;
    auto& value                              = horizontal ? control.x_ : control.y_;
    value = suffix ? std::max(value, double(level)) : std::min(value, double(level));
}

/**
 * @brief Converts y-monotone pieces into visible directed scan edges.
 */
class EdgeBuilder {
public:

    /**
     * @brief Borrow the reusable edge list and copy the vertical clipping limits.
     * @param edges Output records in contour order.
     * @param clip Device-space clipping bounds.
     * @param clipped Whether the viewport cuts the control hull.
     */
    EdgeBuilder(std::vector<ScanEdge>& edges, RasterBounds clip, bool clipped) noexcept
        : edges_(edges), clip_(clip), clipped_(clipped) {
    }

    /**
     * @brief Add a directed line, including implicit closing segments.
     * @param a Starting point in device coordinates.
     * @param b Ending point in device coordinates.
     */
    void Line(Point a, Point b) {
        if (!clipped_ || a.x_ == b.x_ || a.y_ == b.y_) {
            Segment(a, b);
            return;
        }
        const auto start = a, end = b;
        const auto top = double(clip_.top_), bottom = double(clip_.bottom_);
        if (std::max(a.y_, b.y_) <= top || std::min(a.y_, b.y_) >= bottom) {
            return;
        }
        /*
         * Horizontal boundaries discard invisible spans. Vertical boundaries
         * retain their projected winding even when the segment is offscreen.
         */
        for (auto* p : {&a, &b}) {
            if (p->y_ < top || p->y_ > bottom) {
                p->y_ = std::clamp(p->y_, top, bottom);
                p->x_ = float(
                    start.x_ + (p->y_ - start.y_) * (end.x_ - start.x_) / (end.y_ - start.y_));
            }
        }
        const auto left = double(clip_.left_), right = double(clip_.right_);
        if (std::max(a.x_, b.x_) <= left || std::min(a.x_, b.x_) >= right) {
            a.x_ = b.x_ = std::clamp(a.x_, left, right);
        } else {
            for (auto* p : {&a, &b}) {
                if (p->x_ < left || p->x_ > right) {
                    const double x = std::clamp(p->x_, left, right);
                    const Point  crossing{
                        x,
                        float(
                            start.y_ + (x - start.x_) * (end.y_ - start.y_) / (end.x_ - start.x_))};
                    const Point projected{x, p->y_};
                    if (p == &a) {
                        Segment(projected, crossing);
                    } else {
                        Segment(crossing, projected);
                    }
                    *p = crossing;
                }
            }
        }
        Segment(a, b);
    }

    /**
     * @brief Split a quadratic at the interior root of its vertical derivative.
     * @param a Initial point.
     * @param b Control point.
     * @param c Final point.
     */
    void Quadratic(Point a, Point b, Point c) {
        /**
         * @brief Partition a vertically monotone quadratic along the second axis if clipped.
         * @details Points p and r are the endpoints and q is their shared control.
         */
        const auto vertical = [&](Point p, Point q, Point r) {
            if (!clipped_) {
                Monotone(p, q, {}, r, false);
                return;
            }
            /**
             * @brief Restore the transposed endpoints and control for viewport clipping.
             * @details Points u and w are the transposed endpoints, v the control.
             */
            const auto horizontal = [&](Point u, Point v, Point w) {
                ClipCurve(Transpose(u), Transpose(v), {}, Transpose(w), false);
            };
            SplitQuadratic(Transpose(p), Transpose(q), Transpose(r), horizontal);
        };
        SplitQuadratic(a, b, c, vertical);
    }

    /**
     * @brief Split a cubic at its vertical extrema with shared, level tangents.
     * @param a Start point.
     * @param b First control.
     * @param c Second control.
     * @param d End point.
     */
    void Cubic(Point a, Point b, Point c, Point d) {
        /*
         * Clipped paths also need monotone x before projecting their
         * exterior segments. Unclipped paths use only the vertical cuts.
         */
        /**
         * @brief Dispatch one piece whose endpoints are ordered along y.
         * @details Endpoints p and s enclose controls q and r in path order.
         */
        const auto vertical = [&](Point p, Point q, Point r, Point s) {
            if (!clipped_) {
                Monotone(p, q, r, s, true);
                return;
            }
            /**
             * @brief Return the four transposed controls to device coordinates.
             * @details Endpoints u and z enclose controls v and w in transposed axes.
             */
            const auto horizontal = [&](Point u, Point v, Point w, Point z) {
                ClipCurve(Transpose(u), Transpose(v), Transpose(w), Transpose(z), true);
            };
            SplitCubic(Transpose(p), Transpose(q), Transpose(r), Transpose(s), horizontal);
        };
        SplitCubic(a, b, c, d, vertical);
    }

private:

    /**
     * @brief Emit an already clipped chord using its original winding.
     * @param a Start point.
     * @param b End point.
     */
    void Segment(Point a, Point b) {
        const bool reverse = a.y_ > b.y_;
        if (reverse) {
            std::swap(a, b);
        }
        Add(Subpixel(a.x_), Subpixel(a.y_), Subpixel(b.x_), Subpixel(b.y_), reverse ? -1 : 1);
    }

    /**
     * @brief Clip a doubly monotone arc and project the invisible winding onto the sides.
     * @param a Start point.
     * @param b First control.
     * @param c Second control for cubic curves only.
     * @param d End point.
     * @param cubic Whether the arc is cubic.
     */
    void ClipCurve(Point a, Point b, Point c, Point d, bool cubic) {
        /**
         * @brief Cut the current arc at a viewport boundary without changing degree.
         * @details A horizontal cut uses the x axis. The level is an integer pixel edge.
         * A true suffix selects the segment following the cut.
         */
        const auto trim = [&](bool horizontal, int level, bool suffix) {
            if (cubic) {
                Bezier::Segment curve{a, b, c, d, true};
                TrimCubic(curve, horizontal, level, suffix);
                a = curve.start_;
                b = curve.first_;
                c = curve.second_;
                d = curve.end_;
            } else {
                TrimQuadratic(a, b, d, horizontal, float(level), suffix);
            }
        };
        bool reverse = a.y_ > d.y_;
        if (reverse) {
            std::swap(a, d);
            if (cubic) {
                std::swap(b, c);
            }
        }
        if (d.y_ <= clip_.top_ || a.y_ >= clip_.bottom_) {
            return;
        }
        if (a.y_ < clip_.top_) {
            trim(false, clip_.top_, true);
        }
        if (d.y_ > clip_.bottom_) {
            trim(false, clip_.bottom_, false);
        }
        if (a.x_ > d.x_) {
            std::swap(a, d);
            if (cubic) {
                std::swap(b, c);
            }
            reverse = !reverse;
        }
        /**
         * @brief Emit the vertical projection of the trimmed portion in contour order.
         * @details Project the directed interval from the first ordinate to the second
         * onto the vertical line at x, reversing it for a reversed contour.
         */
        const auto project = [&](double x, double from, double to) {
            Segment({x, reverse ? to : from}, {x, reverse ? from : to});
        };
        if (d.x_ <= clip_.left_ || a.x_ >= clip_.right_) {
            project(d.x_ <= clip_.left_ ? clip_.left_ : clip_.right_, a.y_, d.y_);
            return;
        }
        if (a.x_ < clip_.left_) {
            const auto from = a.y_;
            trim(true, clip_.left_, true);
            project(clip_.left_, from, a.y_);
        }
        if (d.x_ > clip_.right_) {
            const auto to = d.y_;
            trim(true, clip_.right_, false);
            project(clip_.right_, d.y_, to);
        }
        if (reverse) {
            Monotone(d, cubic ? c : b, b, a, cubic);
        } else {
            Monotone(a, b, c, d, cubic);
        }
    }

    /**
     * @brief Split a quadratic at its vertical extremum and level the shared tangent.
     * @param a Initial point.
     * @param b Control point.
     * @param c Final point.
     * @param emit Receives each monotone piece in contour order.
     */
    static void SplitQuadratic(Point a, Point b, Point c, const auto& emit) {
        const float start = float(a.y_), control = float(b.y_), end = float(c.y_);
        if (control < std::min(start, end) || control > std::max(start, end)) {
            const float t = (start - control) / (start - control - control + end);
            if (t > 0 && t < 1) {
                const auto first = Interpolate(a, b, t);
                const auto last  = Interpolate(b, c, t);
                const auto split = Interpolate(first, last, t);
                emit(a, {first.x_, split.y_}, split);
                emit(split, {last.x_, split.y_}, c);
                return;
            }
            b.y_ = std::clamp(control, std::min(start, end), std::max(start, end));
        }
        emit(a, b, c);
    }

    /**
     * @brief Partition a cubic at its vertical extrema in the supplied coordinate space.
     * @param a Initial point.
     * @param b First control.
     * @param c Second control.
     * @param d End point.
     * @param emit Callback receiving each ordered piece.
     */
    static void SplitCubic(Point a, Point b, Point c, Point d, const auto& emit) {
        const float y0 = float(a.y_), y1 = float(b.y_), y2 = float(c.y_), y3 = float(d.y_);
        if ((y0 <= y1 && y1 <= y2 && y2 <= y3) || (y0 >= y1 && y1 >= y2 && y2 >= y3)) {
            emit(a, b, c, d);
            return;
        }
        std::array<float, 2> cuts;
        const auto           count =
            UnitRoots(y3 - y0 + 3 * (y1 - y2), 2 * (y0 - y1 - y1 + y2), y1 - y0, cuts);
        if (!count) {
            emit(a, b, c, d);
            return;
        }

        /*
         * Evaluate both cuts against the original controls. Reparameterizing
         * the second cut on a rounded suffix can shift an endpoint by a subpixel.
         */
        Point previous{}, outgoing{};
        for (unsigned i = 0; i < count; ++i) {
            const float t     = cuts[i];
            const auto  ab    = Interpolate(a, b, t);
            const auto  bc    = Interpolate(b, c, t);
            const auto  cd    = Interpolate(c, d, t);
            const auto  left  = Interpolate(ab, bc, t);
            const auto  right = Interpolate(bc, cd, t);
            const auto  split = Interpolate(left, right, t);
            if (!i) {
                emit(a, ab, {left.x_, split.y_}, split);
            } else {
                const auto incoming = Interpolate(left, right, cuts[0]);
                emit(previous, outgoing, {incoming.x_, split.y_}, split);
            }
            if (i + 1 == count) {
                emit(split, {right.x_, split.y_}, cd, d);
            } else {
                previous = split;
                outgoing = {Interpolate(left, right, cuts[1]).x_, split.y_};
            }
        }
    }

    /**
     * @brief Emit the chords of one monotone curve in increasing scanline order.
     * @param a Initial point.
     * @param b First control point.
     * @param c Second control point for a cubic, unused for a quadratic.
     * @param d Final point.
     * @param cubic Whether both controls participate.
     */
    void Monotone(Point a, Point b, Point c, Point d, bool cubic) {
        const int winding = a.y_ > d.y_ ? -1 : 1;
        if (winding < 0) {
            std::swap(a, d);
            if (cubic) {
                std::swap(b, c);
            }
        }
        int       y    = Subpixel(a.y_);
        const int endY = Subpixel(d.y_);
        if (std::max(clip_.top_, (y + 32) >> 6) >= std::min(clip_.bottom_, (endY + 32) >> 6)) {
            return;
        }
        int       x    = Subpixel(a.x_);
        const int endX = Subpixel(d.x_);
        const int bx = Subpixel(b.x_), by = Subpixel(b.y_);
        unsigned  shift, positionShift, deltaShift;
        CurveStep horizontal, vertical;
        if (cubic) {
            const int cx = Subpixel(c.x_), cy = Subpixel(c.y_);
            shift =
                CurveShift(CubicDeviation(x, bx, cx, endX), CubicDeviation(y, by, cy, endY), true);
            horizontal    = CurveStep::Cubic(x, bx, cx, endX, shift);
            vertical      = CurveStep::Cubic(y, by, cy, endY, shift);
            positionShift = std::max(4u, shift) - 4;
            deltaShift    = shift;
        } else {
            shift = CurveShift(
                std::abs((2 * bx - x - endX) >> 2), std::abs((2 * by - y - endY) >> 2), false);
            horizontal    = CurveStep::Quadratic(x, bx, endX, shift);
            vertical      = CurveStep::Quadratic(y, by, endY, shift);
            positionShift = shift - 1;
            deltaShift    = 0;
        }
        /*
         * A recurrence may drift by a subpixel near an extremum. Keep y
         * monotone and pin the last vertex to the original shared endpoint.
         */
        for (unsigned remaining = 1u << shift; remaining > 1; --remaining) {
            const int nextX = horizontal.Next(positionShift, deltaShift);
            const int nextY = std::clamp(vertical.Next(positionShift, deltaShift), y, endY);
            Add(x, y, nextX, nextY, winding);
            x = nextX;
            y = nextY;
        }
        Add(x, y, endX, endY, winding);
    }

    /**
     * @brief Initialize an edge at its first visible pixel center.
     * @param x0 Upper endpoint column in subpixels.
     * @param y0 Upper endpoint row in subpixels.
     * @param x1 Lower endpoint column in subpixels.
     * @param y1 Lower endpoint row in subpixels.
     * @param winding Sign of the original direction before reversing descending edges.
     */
    void Add(int x0, int y0, int x1, int y1, int winding) {
        const int top   = (y0 + 32) >> 6;
        const int first = std::max(clip_.top_, top);
        const int end   = std::min(clip_.bottom_, (y1 + 32) >> 6);
        if (first >= end) {
            return;
        }
        /*
         * Quantize the first intersection before skipping clipped rows.
         * The slope retains sixteen fractional bits throughout the sweep.
         */
        const auto slope   = ((std::int64_t{x1} - x0) * 65536) / (y1 - y0);
        const auto initial = x0 + ((slope * (top * 64 + 32 - y0)) >> 16);
        edges_.push_back({first, end, initial * 1024 + (first - top) * slope, slope, winding});
    }

    /**
     * @brief Reusable storage owned by the caller.
     */
    std::vector<ScanEdge>& edges_;

    /**
     * @brief Visible scanline interval in device pixels.
     */
    RasterBounds clip_;

    /**
     * @brief Whether clipping requires monotonicity on both axes.
     */
    bool clipped_;
};

/**
 * @brief Build directed edges, respecting implicit closure and finer explicit tolerances.
 * @param path Validated device-space path.
 * @param tolerance Curve tolerance in device pixels.
 * @param edges Destination for all visible crossings.
 */
void BuildScanEdges(const Path& path, double tolerance, EdgeBuilder& edges) {
    if (tolerance < 0.1) {
        for (const auto& contour : FlattenPath(path, tolerance)) {
            auto previous = contour.points_.back();
            for (const auto p : contour.points_) {
                edges.Line(previous, p);
                previous = p;
            }
        }
        return;
    }
    Point current{}, start{};
    for (const auto& command : path.Commands()) {
        const auto& [a, b, c] = command.points_;
        switch (command.verb_) {
        case PathVerb::MOVE:
            edges.Line(current, start);
            current = start = a;
            break;
        case PathVerb::LINE:
            edges.Line(current, a);
            current = a;
            break;
        case PathVerb::QUADRATIC:
            edges.Quadratic(current, a, b);
            current = b;
            break;
        case PathVerb::CUBIC:
            edges.Cubic(current, a, b, c);
            current = c;
            break;
        case PathVerb::CLOSE:
            edges.Line(current, start);
            current = start;
            break;
        }
    }
    edges.Line(current, start);
}

/**
 * @brief Advance a crossing to the next pixel center.
 * @param edge Edge spanning both the current and following row.
 */
void Advance(ScanEdge& edge) noexcept {
    edge.x_ += edge.step_;
}

/**
 * @brief Emits the single filled interval between two active edges until the next event.
 * @param a First directed edge.
 * @param b Second directed edge.
 * @param y First scan row.
 * @param end Exclusive band end.
 * @param clip Visible pixels.
 * @param data Writer context.
 * @param writer Coverage callback.
 */
void EmitPair(
    ScanEdge&      a,
    ScanEdge&      b,
    int            y,
    int            end,
    RasterBounds   clip,
    void*          data,
    CoverageWriter writer) {
    for (; y < end; ++y) {
        const int left  = std::max(clip.left_, std::min(a.Column(), b.Column()));
        const int right = std::min(clip.right_, std::max(a.Column(), b.Column()));
        if (left < right) {
            writer(data, {left, y, right, y + 1}, 255);
        }
        if (y + 1 < a.end_) {
            Advance(a);
        }
        if (y + 1 < b.end_) {
            Advance(b);
        }
    }
}

/**
 * @brief Resolve two pairs of crossings without sorting the active list on every row.
 * @param active Four live edges covering the entire band.
 * @param y First row of the band.
 * @param end Exclusive row at the next activation or retirement.
 * @param clip Device bounds used to project offscreen crossings.
 * @param rule Interior winding convention.
 * @param data Borrowed context for the current draw.
 * @param writer Receives disjoint binary spans in scan order.
 */
void EmitFour(
    std::span<ScanEdge*> active,
    int                  y,
    int                  end,
    RasterBounds         clip,
    FillRule             rule,
    void*                data,
    CoverageWriter       writer) {
    /**
     * @brief Order a pair of crossings while keeping each winding with its edge.
     * @details Swap a and b when the first intersection lies farther right.
     */
    const auto order = [](ScanEdge*& a, ScanEdge*& b) {
        if (a->x_ > b->x_) {
            std::swap(a, b);
        }
    };

    /*
     * Closed contours have zero total winding. Only the middle interval
     * can be empty. Recompute the ordering even when two edges cross mid-band.
     */
    auto* a = active[0];
    auto* b = active[1];
    auto* c = active[2];
    auto* d = active[3];
    for (; y < end; ++y) {
        order(a, b);
        order(c, d);
        order(a, c);
        order(b, d);
        order(b, c);

        /*
         * Keep a one-pixel opening between distinct crossings. Closing it
         * changes the topology of narrow holes and self-intersections.
         */
        const int left  = std::max(clip.left_, a->Column());
        const int right = std::min(clip.right_, d->Column());
        const int first = b->Column();
        const int last  = c->Column();
        if ((rule == FillRule::EVEN_ODD || a->winding_ != b->winding_) && first < last) {
            if (left < std::min(first, right)) {
                writer(data, {left, y, std::min(first, right), y + 1}, 255);
            }
            if (std::max(last, left) < right) {
                writer(data, {std::max(last, left), y, right, y + 1}, 255);
            }
        } else if (left < right) {
            writer(data, {left, y, right, y + 1}, 255);
        }

        /*
         * Never extrapolate beyond the final valid sample of a steep edge.
         */
        if (y + 1 < end) {
            Advance(*a);
            Advance(*b);
            Advance(*c);
            Advance(*d);
        }
    }
    for (auto* edge : active) {
        if (edge->end_ > end) {
            Advance(*edge);
        }
    }
}

/**
 * @brief Sweeps nonempty edges in activation order and resolves their integer winding.
 * @param edges Nonhorizontal edges, mutated in place for the duration of the draw.
 * @param clip Device bounds for projecting offscreen crossings.
 * @param rule Winding convention of the closed fill.
 * @param data Writer state.
 * @param writer Receives disjoint binary coverage.
 */
void EmitScanEdges(
    std::span<ScanEdge> edges,
    RasterBounds        clip,
    FillRule            rule,
    void*               data,
    CoverageWriter      writer) {
    std::ranges::sort(edges, {}, &ScanEdge::first_);
    /*
     * Most scanlines have two active edges. Keep short lists entirely on the
     * stack, spilling once if a row actually contains more intersecting edges.
     */
    std::array<ScanEdge*, 8> local;
    std::vector<ScanEdge*>   overflow;
    std::span<ScanEdge*>     slots(local);
    std::size_t              count = 0;
    auto                     next  = edges.begin();
    int                      y     = next->first_;
    while (next != edges.end() || count != 0) {
        if (count == 0) {
            y = next->first_;
        }
        while (next != edges.end() && next->first_ == y) {
            if (count == slots.size()) {
                overflow.resize(std::min(edges.size(), count * 2));
                if (count == local.size()) {
                    std::copy_n(local.data(), count, overflow.data());
                }
                slots = overflow;
            }
            slots[count++] = &*next++;
        }
        auto active = slots.first(count);
        if (count == 2) {
            int end = std::min(active[0]->end_, active[1]->end_);
            if (next != edges.end()) {
                end = std::min(end, next->first_);
            }
            EmitPair(*active[0], *active[1], y, end, clip, data, writer);
            y     = end;
            count = 0;
            if (active[0]->end_ > y) {
                slots[count++] = active[0];
            }
            if (active[1]->end_ > y) {
                slots[count++] = active[1];
            }
            continue;
        }
        if (count == 4) {
            /*
             * A hole or a self-intersection frequently leaves two intervals
             * active for several rows. Compact the edge list only at an event.
             */
            int end = next == edges.end() ? active[0]->end_ : next->first_;
            for (const auto* edge : active) {
                end = std::min(end, edge->end_);
            }
            EmitFour(active, y, end, clip, rule, data, writer);
            y     = end;
            count = 0;
            for (auto* edge : active) {
                if (edge->end_ > y) {
                    slots[count++] = edge;
                }
            }
            continue;
        }
        std::ranges::sort(active, {}, &ScanEdge::x_);
        int  winding = 0;
        int  start   = 0;
        bool open    = false;
        for (auto it = active.begin(); it != active.end(); ++it) {
            auto& edge = **it;
            winding += edge.winding_;
            const bool inside = rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
            if (!open && inside) {
                start = std::max(edge.Column(), clip.left_);
                open  = true;
            } else if (open && !inside) {
                const int end = std::min(edge.Column(), clip.right_);
                if (start < end) {
                    writer(data, {start, y, end, y + 1}, 255);
                }
                open = false;
            }
            if (y + 1 < edge.end_) {
                Advance(edge);
            }
        }
        ++y;
        count = static_cast<std::size_t>(
            std::remove_if(
                active.begin(),
                active.end(),
                [y](const ScanEdge* edge) { return edge->end_ <= y; }) -
            active.begin());
    }
}

}

/**
 * @brief Test whether integer translations preserve all binary curve samples.
 * @param path Unclipped path used when building the cached spans.
 * @param tolerance Requested curve tolerance in device pixels.
 * @return True for exact grid controls and cuts, provided the translated hull
 * remains visible and neither displacement exceeds 32768 pixels in magnitude.
 */
bool CanTranslateBinary(const Path& path, double tolerance) noexcept {
    if (tolerance < 0.1) {
        return false;
    }
    /*
     * Eighth-pixel controls leave three bits for exact midpoint subdivision
     * on the 1/64 grid. The coordinate bound keeps all intermediate sums
     * exactly representable in single precision after translation.
     */
    double start = 0, y = 0;
    for (const auto& command : path.Commands()) {
        for (std::size_t i = 0; i < command.PointCount(); ++i) {
            const auto p = command.points_[i];
            if (std::abs(p.x_) > 16384 || std::abs(p.y_) > 16384 ||
                std::trunc(p.x_ * 8) != p.x_ * 8 || std::trunc(p.y_ * 8) != p.y_ * 8) {
                return false;
            }
        }
        const auto& [a, b, c] = command.points_;
        switch (command.verb_) {
        case PathVerb::MOVE:  start = y = a.y_; break;
        case PathVerb::LINE:  y = a.y_; break;
        case PathVerb::CLOSE: y = start; break;
        case PathVerb::QUADRATIC:
            if (y != b.y_ && (a.y_ < std::min(y, b.y_) || a.y_ > std::max(y, b.y_))) {
                return false;
            }
            y = b.y_;
            break;
        case PathVerb::CUBIC:
            if (!(y <= a.y_ && a.y_ <= b.y_ && b.y_ <= c.y_) &&
                !(y >= a.y_ && a.y_ >= b.y_ && b.y_ >= c.y_) && !(y == c.y_ && a.y_ == b.y_)) {
                return false;
            }
            y = c.y_;
            break;
        }
    }
    return true;
}

/**
 * @brief Evaluates the winding at each row sample without constructing vector contours.
 * @param path Filled geometry with implicit closure of open contours.
 * @param clip Raster bounds in device pixels.
 * @param rule Nonzero or even-odd interior rule.
 * @param tolerance Maximum curve-to-chord deviation.
 * @param data Writer context.
 * @param writer Callback for visible binary spans.
 * @param workspace Optional bounded edge storage for repeated canvas draws.
 * @throws std::bad_alloc If scanline storage cannot grow.
 */
void RasterizeBinary(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace) {
    std::vector<ScanEdge> edges;
    if (workspace) {
        edges.swap(workspace->edges_);
    }
    const auto commands = path.Commands();
    /*
     * A cubic may yield dozens of scan edges from only one command. Estimate the
     * first contour before writing so its edge records need not be repeatedly moved.
     */
    if (commands.size() > edges.capacity()) {
        edges.reserve(std::max(
            std::min<std::size_t>(commands.size(), 256),
            EstimateContourPoints(commands.subspan(1), commands.front().points_[0], tolerance)));
    }
    EdgeBuilder builder(edges, clip, NeedsClipping(path, clip));
    BuildScanEdges(path, tolerance, builder);
    if (!edges.empty()) {
        EmitScanEdges(edges, clip, rule, data, writer);
    }

    /*
     * Return ordinary UI working sets to their owning canvas. A single complex
     * drawing must not permanently increase the resident memory of the renderer.
     */
    constexpr std::size_t kMaxRetainedEdges = 512;
    if (workspace && edges.capacity() <= kMaxRetainedEdges) {
        edges.clear();
        workspace->edges_.swap(edges);
    }
}

}

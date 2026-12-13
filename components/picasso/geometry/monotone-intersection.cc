/**
 * @file monotone-intersection.cc
 * @brief Intersects ordered edge chains without sorting a global set of edge events.
 */

#include "monotone-intersection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Endpoints of one active nonhorizontal edge in ascending device y.
 */
struct Segment {
    /**
     * @brief Endpoint with the smaller y.
     */
    Point top_;

    /**
     * @brief Endpoint with the greater y.
     */
    Point bottom_;

    /**
     * @brief Horizontal endpoint difference, exact for the linear fast path.
     */
    double dx_;

    /**
     * @brief Positive vertical span used to normalize each ordinate.
     */
    double dy_;

    /**
     * @brief Whether the two x endpoints satisfy the exact-subtraction bound.
     */
    bool linear_;

    /**
     * @brief Interpolates the edge with the same arithmetic as the general sweep.
     * @param y Height within this segment.
     * @return Horizontal position.
     */
    [[nodiscard]] double X(double y) const noexcept {
        if (y == top_.y_) {
            return top_.x_;
        }
        if (y == bottom_.y_) {
            return bottom_.x_;
        }
        return std::lerp(top_.x_, bottom_.x_, (y - top_.y_) / (bottom_.y_ - top_.y_));
    }
};

/**
 * @brief Borrows the vertices of an ascending contour side and exposes one active edge.
 */
class Side {
public:

    /**
     * @brief Starts at the first nonhorizontal edge of a validated side.
     * @param points Borrowed contour.
     * @param first Index of its minimum y.
     * @param backward Whether to follow vertices in reverse order.
     */
    Side(std::span<const Point> points, std::size_t first, bool backward) noexcept
        : points_(points), current_(first), backward_(backward) {
        Advance();
    }

    /**
     * @brief Advances to the next ascending edge, skipping horizontal plateaus.
     * @pre The side contains an unconsumed edge above the current scanline.
     */
    void Advance() noexcept {
        const Point first = points_[current_];
        do {
            edge_.top_ = points_[current_];
            current_   = Next(current_);
        } while (points_[current_].y_ == first.y_);
        edge_.bottom_ = points_[current_];
        edge_.dx_     = edge_.bottom_.x_ - edge_.top_.x_;
        edge_.dy_     = edge_.bottom_.y_ - edge_.top_.y_;
        const auto lo = std::min(edge_.top_.x_, edge_.bottom_.x_);
        const auto hi = std::max(edge_.top_.x_, edge_.bottom_.x_);
        edge_.linear_ = lo >= 0.0 ? hi <= 2.0 * lo : lo >= 2.0 * hi;
    }

    /**
     * @brief Reads the edge covering the current scanline.
     * @return Borrowed active edge until the next advance.
     */
    [[nodiscard]] const Segment& Edge() const noexcept {
        return edge_;
    }

private:

    /**
     * @brief Wraps the index at the end of the borrowed closed contour.
     * @param i Current vertex.
     * @return Vertex after one step in the selected direction.
     */
    [[nodiscard]] std::size_t Next(std::size_t i) const noexcept {
        return backward_ ? (i ? i - 1 : points_.size() - 1) : (i + 1 == points_.size() ? 0 : i + 1);
    }

    /**
     * @brief Contour storage owned by the caller.
     */
    std::span<const Point> points_;

    /**
     * @brief Most recently consumed vertex.
     */
    std::size_t current_ = 0;

    /**
     * @brief Whether traversal moves toward decreasing vertex indices.
     */
    bool backward_ = false;

    /**
     * @brief Ascending segment used by the four-edge sweep.
     */
    Segment edge_{};
};

/**
 * @brief Emits the overlap of two intervals whose edges keep their ordering through one band.
 * @param output Result trapezoids.
 * @param top Top boundary.
 * @param bottom Bottom boundary.
 * @param upper Four intersections at the top boundary.
 * @param lower Four intersections at the bottom boundary.
 */
void EmitOverlap(
    std::vector<Trapezoid>&      output,
    double                       top,
    double                       bottom,
    const std::array<double, 4>& upper,
    const std::array<double, 4>& lower) {
    /*
     * Path coordinates are bounded by 2^20, so all midpoint sums are finite.
     */
    const std::array mid{
        0.5 * (upper[0] + lower[0]),
        0.5 * (upper[1] + lower[1]),
        0.5 * (upper[2] + lower[2]),
        0.5 * (upper[3] + lower[3])};
    const unsigned a = mid[0] > mid[1], b = 2 + (mid[2] > mid[3]);
    const auto     left  = mid[a] > mid[b] ? a : b;
    const auto     right = mid[a ^ 1] < mid[b ^ 1] ? (a ^ 1) : (b ^ 1);
    if (mid[left] < mid[right]) {
        output.push_back({top, bottom, upper[left], upper[right], lower[left], lower[right]});
    }
}

}

/**
 * @brief Verifies that y increases to the maximum and decreases until the loop closes.
 * @param points One flattened contour.
 * @return Traversal endpoints or no value for multiple vertical turns.
 */
std::optional<MonotoneRange> FindMonotoneRange(std::span<const Point> points) noexcept {
    if (points.size() < 3) {
        return std::nullopt;
    }
    const auto [lo, hi] = std::ranges::minmax_element(points, {}, &Point::y_);
    if (lo->y_ == hi->y_) {
        return std::nullopt;
    }
    const auto first     = static_cast<std::size_t>(lo - points.begin());
    const auto last      = static_cast<std::size_t>(hi - points.begin());
    auto       i         = first;
    bool       ascending = true;
    do {
        if (i == last) {
            ascending = false;
        }
        const auto next = i + 1 == points.size() ? 0 : i + 1;
        if (ascending ? points[next].y_ < points[i].y_ : points[next].y_ > points[i].y_) {
            return std::nullopt;
        }
        i = next;
    } while (i != first);
    return MonotoneRange{first, last};
}

/**
 * @brief Merges the two ascending chains at their vertex heights.
 * @param points Single implicitly closed contour.
 * @param range Indices of its validated minimum and maximum ordinates.
 * @param spans Empty output storage with optional spare capacity.
 * @return True on completion, false if the general intersection sweep is needed.
 */
bool TessellateMonotone(
    std::span<const Point>  points,
    MonotoneRange           range,
    std::vector<Trapezoid>& spans) {
    Side         forward(points, range.first, false), backward(points, range.first, true);
    double       top   = points[range.first].y_;
    const double limit = points[range.second].y_;
    spans.reserve(points.size());
    while (top < limit) {
        const auto&  a      = forward.Edge();
        const auto&  b      = backward.Edge();
        const double bottom = std::min(a.bottom_.y_, b.bottom_.y_);
        const double ax = a.X(top), bx = b.X(top);
        const double ay = a.X(bottom), by = b.X(bottom);
        if ((ax < bx && ay > by) || (ax > bx && ay < by)) {
            spans.clear();
            return false;
        }

        /*
         * A pair of coincident edges cancels for either fill rule. Use the
         * general sweep's midpoint test even when rounding collapses a thin slab.
         */
        const double middle = std::midpoint(top, bottom);
        const double am = a.X(middle), bm = b.X(middle);
        if (am < bm) {
            spans.push_back({top, bottom, ax, bx, ay, by});
        } else if (bm < am) {
            spans.push_back({top, bottom, bx, ax, by, ay});
        }
        if (bottom == limit) {
            break;
        }
        if (a.bottom_.y_ == bottom) {
            forward.Advance();
        }
        if (b.bottom_.y_ == bottom) {
            backward.Advance();
        }
        top = bottom;
    }
    return true;
}

/**
 * @brief Merge four ordered sides when one monotone contour encloses the other.
 * @param contours Two implicitly closed contours in either order.
 * @param rule Winding or parity test for the enclosed interval.
 * @param spans Empty destination, cleared if the general sweep is required.
 * @return True when every band has a certified boundary order.
 * @throws std::bad_alloc On output storage growth.
 */
bool TessellateNested(
    std::span<const Contour> contours,
    FillRule                 rule,
    std::vector<Trapezoid>&  spans) {
    if (contours.size() != 2) {
        return false;
    }
    std::span<const Point> outer  = contours[0].points_;
    std::span<const Point> inner  = contours[1].points_;
    auto                   first  = FindMonotoneRange(outer);
    auto                   second = FindMonotoneRange(inner);
    if (!first || !second) {
        return false;
    }
    if (outer[first->first].y_ > inner[second->first].y_) {
        std::swap(outer, inner);
        std::swap(first, second);
    }
    double       top   = outer[first->first].y_;
    const double limit = outer[first->second].y_;
    const double begin = inner[second->first].y_, end = inner[second->second].y_;
    if (top >= begin || limit <= end) {
        return false;
    }

    /*
     * Each side advances only at its own vertex heights. Splitting at the inner
     * extrema also preserves the general sweep's exact integration boundaries.
     */
    Side a(outer, first->first, false), b(outer, first->first, true);
    Side c(inner, second->first, false), d(inner, second->first, true);
    spans.reserve(outer.size() + 2 * inner.size());
    while (top < limit) {
        double     bottom = std::min(a.Edge().bottom_.y_, b.Edge().bottom_.y_);
        const bool active = top >= begin && top < end;
        if (active) {
            bottom = std::min(bottom, std::min(c.Edge().bottom_.y_, d.Edge().bottom_.y_));
        } else if (top < begin) {
            bottom = std::min(bottom, begin);
        }

        /*
         * Order at the midpoint determines winding. Order at both endpoints
         * proves that no pair of linear sides crosses inside this open band.
         */
        const auto   middle = std::midpoint(top, bottom);
        const auto   ax = a.Edge().X(middle), bx = b.Edge().X(middle);
        const bool   reverse = ax > bx;
        const auto&  left    = reverse ? b.Edge() : a.Edge();
        const auto&  right   = reverse ? a.Edge() : b.Edge();
        const double lt = left.X(top), lb = left.X(bottom);
        const double rt = right.X(top), rb = right.X(bottom);
        if (ax == bx || lt > rt || lb > rb) {
            spans.clear();
            return false;
        }
        if (active) {
            const auto   cx = c.Edge().X(middle), dx = d.Edge().X(middle);
            const bool   reversedInner = cx > dx;
            const auto&  start         = reversedInner ? d.Edge() : c.Edge();
            const auto&  stop          = reversedInner ? c.Edge() : d.Edge();
            const double st = start.X(top), sb = start.X(bottom);
            const double et = stop.X(top), eb = stop.X(bottom);
            if (cx == dx || lt >= st || lb >= sb || et >= rt || eb >= rb || st > et || sb > eb ||
                std::min(ax, bx) >= std::min(cx, dx) || std::max(cx, dx) >= std::max(ax, bx)) {
                spans.clear();
                return false;
            }
            if (rule == FillRule::EVEN_ODD || reverse != reversedInner) {
                spans.push_back({top, bottom, lt, st, lb, sb});
                spans.push_back({top, bottom, et, rt, eb, rb});
            } else {
                spans.push_back({top, bottom, lt, rt, lb, rb});
            }
            /*
             * Stop at the final vertex of the inner loop. Advancing further would
             * walk a descending edge or wrap around the closing plateau.
             */
            if (bottom < end) {
                if (c.Edge().bottom_.y_ == bottom) {
                    c.Advance();
                }
                if (d.Edge().bottom_.y_ == bottom) {
                    d.Advance();
                }
            }
        } else {
            spans.push_back({top, bottom, lt, rt, lb, rb});
        }
        if (bottom == limit) {
            break;
        }
        if (a.Edge().bottom_.y_ == bottom) {
            a.Advance();
        }
        if (b.Edge().bottom_.y_ == bottom) {
            b.Advance();
        }
        top = bottom;
    }
    return true;
}

/**
 * @brief Advances four edges and splits only the slabs that actually contain a crossing.
 * @param a First contour.
 * @param b Second contour.
 * @param first Verified extrema on the first contour.
 * @param second Verified extrema on the second contour.
 * @return Filled intersection.
 */
std::vector<Trapezoid> IntersectMonotone(
    std::span<const Point> a,
    std::span<const Point> b,
    MonotoneRange          first,
    MonotoneRange          second) {
    std::array sides{
        Side(a, first.first, false),
        Side(a, first.first, true),
        Side(b, second.first, false),
        Side(b, second.first, true)};
    double                 top   = std::max(a[first.first].y_, b[second.first].y_);
    const double           limit = std::min(a[first.second].y_, b[second.second].y_);
    std::vector<Trapezoid> output;
    if (top < limit) {
        output.reserve(std::min(a.size(), b.size()));
    }
    std::array<double, 4>   upper{};
    bool                    firstBand = true;
    std::array<unsigned, 4> order{0, 1, 2, 3};
    /**
     * @brief Checks whether adjacent edges still obey their established horizontal order.
     * @param positions Edge abscissas at one end of the slab.
     * @return True if this ordering permits endpoint ties.
     */
    const auto ordered = [&](const std::array<double, 4>& positions) {
        return positions[order[0]] <= positions[order[1]] &&
               positions[order[1]] <= positions[order[2]] &&
               positions[order[2]] <= positions[order[3]];
    };
    while (top < limit) {
        std::array<const Segment*, 4> edges;
        double                        bottom = limit;
        for (std::size_t i = 0; i < sides.size(); ++i) {
            bool newEdge = firstBand;
            while (sides[i].Edge().bottom_.y_ <= top) {
                sides[i].Advance();
                newEdge = true;
            }
            edges[i] = &sides[i].Edge();
            if (newEdge) {
                upper[i] = edges[i]->X(top);
            }
            bottom = std::min(bottom, edges[i]->bottom_.y_);
        }
        /*
         * Same-sign endpoints within a factor of two have an exact difference.
         * Their interpolant recovers both endpoints and is monotone between them.
         * Evaluate all four lanes together when no edge needs the general lerp.
         */
        const bool linear =
            edges[0]->linear_ && edges[1]->linear_ && edges[2]->linear_ && edges[3]->linear_;
        const auto positions = [&](double y) {
            std::array<double, 4> x;
            if (linear) {
                for (unsigned i = 0; i < x.size(); ++i) {
                    const auto& edge = *edges[i];
                    const auto  t    = (y - edge.top_.y_) / edge.dy_;
                    x[i]             = edge.top_.x_ + t * edge.dx_;
                }
            } else {
                for (unsigned i = 0; i < x.size(); ++i) {
                    x[i] = edges[i]->X(y);
                }
            }
            return x;
        };
        const auto lower = positions(bottom);
        /*
         * Straight edges in the same order at both ends cannot cross in the
         * interior. Two consecutive endpoints from one operand leave no overlap.
         */
        if (ordered(upper) && ordered(lower)) {
            if (order[0] / 2 != order[1] / 2) {
                EmitOverlap(output, top, bottom, upper, lower);
            }
            upper     = lower;
            firstBand = false;
            top       = bottom;
            continue;
        }
        std::sort(order.begin(), order.end(), [&](unsigned i, unsigned j) {
            return lower[i] < lower[j];
        });
        std::array<double, 6> cuts;
        unsigned              count = 0;
        for (unsigned i = 0; i < 3; ++i) {
            for (unsigned j = i + 1; j < 4; ++j) {
                if ((upper[i] < upper[j] && lower[i] > lower[j]) ||
                    (upper[i] > upper[j] && lower[i] < lower[j])) {
                    /*
                     * Use the entire shared edge interval to match crossing coordinates
                     * independently of unrelated vertices that split this slab.
                     */
                    const double from  = std::max(edges[i]->top_.y_, edges[j]->top_.y_);
                    const double to    = std::min(edges[i]->bottom_.y_, edges[j]->bottom_.y_);
                    const double start = edges[i]->X(from) - edges[j]->X(from);
                    const double end   = edges[i]->X(to) - edges[j]->X(to);
                    const double cross = std::lerp(from, to, start / (start - end));
                    if (cross > top && cross < bottom) {
                        cuts[count++] = cross;
                    }
                }
            }
        }
        if (count) {
            std::sort(cuts.begin(), cuts.begin() + count);
            for (unsigned i = 0; i < count; ++i) {
                if (cuts[i] > top) {
                    const auto at = positions(cuts[i]);
                    EmitOverlap(output, top, cuts[i], upper, at);
                    top   = cuts[i];
                    upper = at;
                }
            }
        }
        EmitOverlap(output, top, bottom, upper, lower);
        upper     = lower;
        firstBand = false;
        top       = bottom;
    }
    return output;
}

}

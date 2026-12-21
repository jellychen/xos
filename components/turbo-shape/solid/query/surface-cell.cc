/**
 * @file surface-cell.cc
 * @brief Builds Bezier leaf boxes and applies the SMLib subdivision tests.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "surface-cell.h"

#include "bezier-stack.h"
#include "bezier-strips.h"
#include "box-frame.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/surface/tensor-evaluator.h"

#include <numbers>

namespace XOS::TS::Solid::Detail {

namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;
using Frame = std::array<Point, 3>;

constexpr double kZone    = 1.e-5;
constexpr double kZero    = 1.e-12;
constexpr double kSquared = 1.e-24;

using Box::Bounds;
using Box::Determinant;

/**
 * @brief Clips a line against three pairs of planes and validates the interval midpoint.
 * @param origin World line origin.
 * @param direction Line vector in world space.
 * @param low Lower corner in box coordinates.
 * @param high Upper corner in box coordinates.
 * @param frame Optional pseudo box frame.
 * @return Signed entry and exit parameters.
 */
std::optional<UV>
Slabs(Point origin, Point direction, Point low, Point high, const Frame* frame) noexcept {
    constexpr double kBig      = 1.e20;
    constexpr double kInfinite = 1234567.;
    const auto       unbounded = [](double x) {
        return std::abs(x) == kInfinite || std::abs(x) == 1111.111;
    };
    auto from = low - origin, to = high - origin, speed = direction;
    if (frame) {
        const auto& [x, y, z] = *frame;
        const Point a         = low.x * x + low.y * y + low.z * z - origin;
        const Point b         = high.x * x + high.y * y + high.z * z - origin;
        for (int i = 0; i < 3; ++i) {
            const auto normal = glm::cross((*frame)[(i + 1) % 3], (*frame)[(i + 2) % 3]);
            from[i]           = glm::dot(a, normal);
            to[i]             = glm::dot(b, normal);
            speed[i]          = glm::dot(direction, normal);
        }
    }
    Point enter(-kBig), exit(kBig);
    for (int i = 0; i < 3; ++i) {
        if (speed[i] > kZero) {
            enter[i] = !frame && unbounded(low[i]) ? -kInfinite : from[i] / speed[i];
            exit[i]  = !frame && unbounded(high[i]) ? kInfinite : to[i] / speed[i];
        } else if (speed[i] < -kZero) {
            enter[i] = !frame && unbounded(high[i]) ? -kInfinite : to[i] / speed[i];
            exit[i]  = !frame && unbounded(low[i]) ? kInfinite : from[i] / speed[i];
        }
    }
    const double start = std::max({enter.y, enter.x, enter.z}),
                 end   = std::min({exit.y, exit.x, exit.z});
    const double mid   = (start + end) / 2.;
    auto         point = origin + mid * direction;
    const double tol =
        kZero * (1. + std::max({std::abs(point.x), std::abs(point.y), std::abs(point.z)}));
    if (frame) {
        const auto& [x, y, z] = *frame;
        const double det      = Determinant(x, y, z);
        point =
            Point(Determinant(point, y, z), Determinant(x, point, z), Determinant(x, y, point)) /
            det;
    }
    if (!Finite(point) || glm::any(glm::lessThan(point, low - tol)) ||
        glm::any(glm::greaterThan(point, high + tol))) {
        return {};
    }
    if (std::abs(start - end) < kZero) {
        return UV(mid);
    }
    if (start >= end) {
        return {};
    }
    return UV(start, end);
}

/**
 * @brief Constructs orthogonal directions from opposite corner differences.
 * @param poles Cartesian controls in U-fast order.
 * @param width Number of U controls.
 * @return Frame of the candidate pseudo box.
 */
Frame Axes(std::span<const Point> poles, unsigned width) noexcept {
    const auto a = poles.front(), b = poles[width - 1], c = poles[poles.size() - width],
               d = poles.back();
    return Box::MakeFrame((a - b) + (c - d), (a - c) + (b - d));
}

/**
 * @brief Selects the smaller local or inherited box and expands both bounds.
 * @param poles Cartesian controls.
 * @param width U control count.
 * @param parent Optional parent frame.
 * @param cell Output bounds and frame.
 * @return True for finite bounds.
 */
bool Enclose(
    std::span<const Point> poles,
    unsigned               width,
    const Frame*           parent,
    SurfaceCell&           cell) noexcept {
    cell.low_ = cell.high_ = poles.front();
    for (auto p : poles) {
        cell.low_  = glm::min(cell.low_, p);
        cell.high_ = glm::max(cell.high_, p);
    }
    cell.axes_          = Axes(poles, width);
    const double volume = Bounds(poles, cell.axes_, cell.lower_, cell.upper_);
    if (parent) {
        Point lo, hi;
        if (Bounds(poles, *parent, lo, hi) < volume - kZero) {
            cell.axes_  = *parent;
            cell.lower_ = lo;
            cell.upper_ = hi;
        }
    }
    cell.low_ -= kZone;
    cell.high_ += kZone;
    cell.lower_ -= kZone;
    cell.upper_ += kZone;
    return std::isfinite(volume) && Finite(cell.lower_) && Finite(cell.upper_);
}

/**
 * @brief Measures deviation from the infinite line through the first and last distinct controls.
 * @param count Number of points.
 * @param at Indexed polyline accessor.
 * @param diagonal Skip collapsed diagonals that reach the first interior point.
 * @param sampled Test only interior quarter stations on a sampled diagonal.
 * @return Maximum squared chord height.
 */
double Chord(unsigned count, const auto& at, bool diagonal = false, bool sampled = false) noexcept {
    const auto origin    = at(0);
    auto       direction = at(count - 1) - origin;
    unsigned   last      = count - 1;
    while (last > 1 && glm::dot(direction, direction) < kSquared) {
        direction = at(--last) - origin;
    }
    if (diagonal && last == 1) {
        return 0.;
    }
    const double squared = glm::dot(direction, direction);
    if (squared < kSquared) {
        return 0.;
    }
    double maximum = 0.;
    for (unsigned i = 1; i < count - unsigned(sampled); ++i) {
        const auto   point  = at(i);
        const double t      = glm::dot(point - origin, direction) / squared;
        const auto   offset = point - (origin + direction * t);
        maximum             = std::max(maximum, glm::dot(offset, offset));
    }
    return maximum;
}

/**
 * @brief Sums successive control edge turns, skipping points inside the zone tolerance.
 * @param count Number of points.
 * @param at Indexed polyline accessor.
 * @param sampled Stop at a collapsed sampled edge instead of skipping short control edges.
 * @return Total turning angle in radians.
 */
double Turning(unsigned count, const auto& at, bool sampled) noexcept {
    auto   last = at(0);
    Point  previous(0.);
    double sum = 0.;
    for (unsigned i = 1; i < count; ++i) {
        if (!sampled && sum > 10.) {
            return sum * ((count - 1) / i);
        }
        const auto   delta  = at(i) - last;
        const double length = glm::length(delta);
        if (sampled && length < kZero) {
            break;
        }
        if (!sampled && length < kZone) {
            continue;
        }
        const auto tangent = delta / length;
        if (glm::dot(previous, previous) > kSquared) {
            sum += std::acos(std::clamp(glm::dot(tangent, previous), -1., 1.));
        }
        previous = tangent;
        last     = at(i);
    }
    return sum;
}

/**
 * @brief Evaluates both parametric diagonals and the corresponding control diagonals.
 * @param net Single Bezier patch.
 * @param poles Cartesian control net.
 * @param cell Native parameter bounds.
 * @return Maximum diagonal chord height or failure.
 */
std::optional<double>
Diagonal(const Tensor& net, std::span<const Point> poles, const SurfaceCell& cell) noexcept {
    const unsigned width = net.basis_[0].Degree() + 1, height = net.basis_[1].Degree() + 1;
    const unsigned count   = std::min(width, height);
    double         maximum = 0.;
    for (unsigned side = 0; side < 2; ++side) {
        std::array<Point, 5> samples;
        for (unsigned i = 0; i <= 4; ++i) {
            const auto uv = i == 0   ? UV(cell.start_.x, side ? cell.end_.y : cell.start_.y)
                            : i == 4 ? UV(cell.end_.x, side ? cell.start_.y : cell.end_.y)
                                     : cell.start_ + UV(.25 * i, side ? 1. - .25 * i : .25 * i) *
                                                         (cell.end_ - cell.start_);
            if (!TensorEvaluator::Position(net, uv, samples[i])) {
                return {};
            }
        }
        maximum = std::max(maximum, Chord(5, [&](unsigned i) { return samples[i]; }, true, true));
        maximum = std::max(
            maximum,
            Chord(
                count,
                [&](unsigned i) { return poles[(side ? height - 1 - i : i) * width + i]; },
                true));
    }
    return std::sqrt(maximum);
}

/**
 * @brief Measures the maximum turn along the two families of control polygons or sample rows.
 * @param points U-fast Cartesian array.
 * @param width U count.
 * @param height V count.
 * @param sampled Selects the sampled surface tolerance.
 * @return Maximum U and V angles in degrees.
 */
UV Angles(std::span<const Point> points, unsigned width, unsigned height, bool sampled) noexcept {
    UV angles(0.);
    for (unsigned j = 0; j < height; ++j) {
        angles.x = std::max(
            angles.x, Turning(width, [&](unsigned i) { return points[j * width + i]; }, sampled));
    }
    for (unsigned i = 0; i < width; ++i) {
        angles.y = std::max(
            angles.y, Turning(height, [&](unsigned j) { return points[j * width + i]; }, sampled));
    }
    return angles * (180. / std::numbers::pi);
}

/**
 * @brief Chooses the chord-height or turning-angle subdivision direction.
 * @param original Original tensor for the extreme-turn sampling branch.
 * @param net Bezier control net.
 * @param points Cartesian control points.
 * @param cell Expanded leaf candidate.
 * @param limits Chord and angular tolerances.
 * @return U or V index, two for a leaf, or no value on evaluation failure.
 */
std::optional<int> Direction(
    const Tensor&          original,
    const Tensor&          net,
    std::span<const Point> points,
    const SurfaceCell&     cell,
    UV                     limits) noexcept {
    const unsigned width = net.basis_[0].Degree() + 1, height = net.basis_[1].Degree() + 1;
    const auto     range = cell.end_ - cell.start_;
    double         depth = cell.upper_.z - cell.lower_.z;
    if (limits.x <= 2. * kZone) {
        depth = std::max(0., depth - 2. * kZone);
    }
    if (limits.x * limits.x >= kZero && depth * depth > limits.x * limits.x) {
        UV deviation(0.);
        for (unsigned j = 0; j < height; ++j) {
            deviation.x = std::max(
                deviation.x, Chord(width, [&](unsigned i) { return points[j * width + i]; }));
        }
        for (unsigned i = 0; i < width; ++i) {
            deviation.y = std::max(
                deviation.y, Chord(height, [&](unsigned j) { return points[j * width + i]; }));
        }
        deviation = glm::sqrt(deviation);
        if (deviation.x <= limits.x && deviation.y <= limits.x) {
            const auto diagonal = Diagonal(net, points, cell);
            if (!diagonal) {
                return {};
            }
            if (*diagonal > limits.x) {
                const auto mid = (cell.start_ + cell.end_) / 2.;
                const auto jet = TensorEvaluator(net).Evaluate(mid.x, mid.y, false);
                if (!jet) {
                    return {};
                }
                return glm::dot(jet->du_, jet->du_) * range.x <
                               glm::dot(jet->dv_, jet->dv_) * range.y
                           ? 1
                           : 0;
            }
        }
        return deviation.y > deviation.x ? 1 : 0;
    }
    auto angles = Angles(points, width, height, false);
    if (angles.x > 540. || angles.y > 540.) {
        std::array<Point, 25> samples;
        for (unsigned j = 0; j < 5; ++j) {
            for (unsigned i = 0; i < 5; ++i) {
                const UV uv(
                    i == 4 ? cell.end_.x : cell.start_.x + .25 * i * range.x,
                    j == 4 ? cell.end_.y : cell.start_.y + .25 * j * range.y);
                if (!TensorEvaluator::Position(original, uv, samples[j * 5 + i])) {
                    return {};
                }
            }
        }
        angles = Angles(samples, 5, 5, true);
    }
    if (angles.x <= limits.y && angles.y <= limits.y) {
        return 2;
    }
    return angles.y > angles.x ? 1 : 0;
}

/**
 * @brief Visits children in lower then upper parameter order, retaining the parent frame.
 * @param original Natural tensor before Bezier decomposition.
 * @param stack Reusable subdivision controls.
 * @param depth Current level.
 * @param net Current Bezier piece.
 * @param parent Optional parent bounds.
 * @param normals Build the normal field bounds.
 * @param limits Chord height and angle limits.
 * @param cells Accumulated terminal boxes.
 * @return False if the subdivision cannot be evaluated.
 */
bool Visit(
    const Tensor&             original,
    BezierStack&              stack,
    unsigned                  depth,
    Tensor*                   net,
    const SurfaceCell*        parent,
    bool                      normals,
    UV                        limits,
    std::vector<SurfaceCell>& cells) {
    if (!net) {
        return false;
    }
    const auto  u = net->basis_[0].Range(), v = net->basis_[1].Range();
    SurfaceCell cell;
    cell.start_ = {u.x, v.x};
    cell.end_   = {u.y, v.y};
    std::optional<int> split;
    {
        std::array<Point, 17 * 17> storage;
        auto                       points = std::span(storage).first(net->controls_.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto& h = net->controls_[i];
            points[i]     = Point(h) / h.w;
            if (!Finite(points[i])) {
                return false;
            }
        }
        if (!Enclose(
                points, net->basis_[0].Degree() + 1, parent ? &parent->axes_ : nullptr, cell)) {
            return false;
        }
        if (normals) {
            cell.polar_ = PolarBox::Build(*net, points, parent ? &parent->polar_ : nullptr);
        }
        split = Direction(original, *net, points, cell, limits);
    }
    if (!split) {
        return false;
    }
    int axis = *split;
    if (axis < 2) {
        const auto extent = cell.end_ - cell.start_;
        const auto a = original.basis_[0].Range(), b = original.basis_[1].Range();
        const UV   size(a.y - a.x, b.y - b.x);
        if (extent[axis] < size[axis] * .001) {
            axis = extent[1 - axis] > size[1 - axis] / 100. ? 1 - axis : 2;
        }
    }
    if (axis == 2) {
        cells.push_back(cell);
        return true;
    }
    const double cut   = (cell.start_[axis] + cell.end_[axis]) / 2.;
    auto*        upper = stack.Split(*net, depth, axis, cut);
    return upper && Visit(original, stack, depth + 1, net, &cell, normals, limits, cells) &&
           Visit(original, stack, depth + 1, upper, &cell, normals, limits, cells);
}

/**
 * @brief First generation patch bounds and endpoints of a chain of leaf runs.
 */
struct Block {
    Point       low_{}, high_{};
    std::size_t first_ = 0, last_ = 0;
};

/**
 * @brief Computes the squared diagonal of the union used by BuildTreeTop.
 * @param a First node.
 * @param b Second node.
 * @return Squared spatial diagonal.
 */
double CombinedSize(const Block& a, const Block& b) noexcept {
    const auto size = glm::max(a.high_, b.high_) - glm::min(a.low_, b.low_);
    return glm::dot(size, size);
}

/**
 * @brief Pairs adjacent first-generation patches until only the root remains.
 * @param blocks V-fast first generation grid, reduced in place.
 * @param rows U span count.
 * @param offsets Start of each original run and a final sentinel.
 * @param cells Output in depth-first tree order.
 */
void Order(
    std::vector<Block>&             blocks,
    std::size_t                     rows,
    const std::vector<std::size_t>& offsets,
    std::vector<SurfaceCell>&       cells) {
    auto columns = blocks.size() / rows;
    if (rows == 1 || columns == 1) {
        return;
    }
    std::vector<std::size_t> next(blocks.size(), blocks.size());
    while (rows > 1 || columns > 1) {
        const bool alongV =
            rows == 1 || (columns > 1 && CombinedSize(blocks[0], blocks[1]) <
                                             CombinedSize(blocks[0], blocks[columns]));
        const auto  du = alongV ? 1u : 2u, dv = alongV ? 2u : 1u;
        std::size_t target = 0;
        for (std::size_t i = 0; i < rows; i += du) {
            for (std::size_t j = 0; j < columns; j += dv) {
                const auto start = i * columns + j;
                auto       group = blocks[start];
                if (i + du <= rows && j + dv <= columns) {
                    const auto& partner = blocks[start + (alongV ? 1 : columns)];
                    group.low_          = glm::min(group.low_, partner.low_);
                    group.high_         = glm::max(group.high_, partner.high_);
                    next[group.last_]   = partner.first_;
                    group.last_         = partner.last_;
                }
                blocks[target++] = group;
            }
        }
        rows    = (rows + du - 1) / du;
        columns = (columns + dv - 1) / dv;
    }
    std::size_t first = 0;
    while (first + 1 < next.size() && next[first] == first + 1) {
        ++first;
    }
    if (first + 1 == next.size()) {
        return;
    }
    std::vector<SurfaceCell> ordered;
    ordered.reserve(cells.size() - offsets[first + 1]);
    for (auto i = next[first]; i < next.size(); i = next[i]) {
        ordered.insert(ordered.end(), cells.begin() + offsets[i], cells.begin() + offsets[i + 1]);
    }
    std::copy(ordered.begin(), ordered.end(), cells.begin() + offsets[first + 1]);
}

}

/**
 * @brief Uses the oriented planes of the expanded pseudo box for the zero distance test.
 * @param point Point on the line.
 * @param distance Extra plane separation in world units.
 * @return True for a point in the box within numerical zero.
 */
bool SurfaceCell::Contains(Point point, double distance) const noexcept {
    const Point low       = lower_ - distance;
    const Point size      = upper_ + distance - low;
    const auto& [x, y, z] = axes_;
    const Point  origin   = x * low.x + y * low.y + z * low.z;
    const Frame  edges{x * size.x, y * size.y, z * size.z};
    const double sign = Determinant(x, y, z) > 0. ? 1. : -1.;
    for (int i = 0; i < 3; ++i) {
        const int    j = (i + 1) % 3, k = (i + 2) % 3;
        const auto   cross  = glm::cross(axes_[j], axes_[k]);
        const auto   normal = sign * cross / glm::length(cross);
        const auto   base   = origin + .5 * (edges[j] + edges[k]);
        const double value  = glm::dot(normal, point);
        if (glm::dot(base, normal) - value > kZero ||
            value - glm::dot(base + edges[i], normal) > kZero) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Intersects the two signed line intervals before applying the final expansion.
 * @param origin World line origin.
 * @param direction Nonzero world direction.
 * @param tolerance World box expansion tolerance.
 * @param distance Oriented box expansion tolerance.
 * @return Bounded search interval or no value.
 */
std::optional<glm::dvec2>
SurfaceCell::Clip(Point origin, Point direction, double tolerance, double distance) const noexcept {
    if (!Finite(origin) || !Finite(direction) || glm::dot(direction, direction) < kSquared ||
        !std::isfinite(tolerance) || tolerance < 0. || !std::isfinite(distance) || distance < 0.) {
        return {};
    }
    const auto world = Slabs(origin, direction, low_ - tolerance, high_ + tolerance, nullptr);
    if (!world) {
        return {};
    }
    const auto local = Slabs(origin, direction, lower_ - distance, upper_ + distance, &axes_);
    if (!local) {
        return {};
    }
    const auto start = std::max(local->x, world->x), end = std::min(local->y, world->y);
    if (start > end) {
        return {};
    }
    return UV(start - 2. * tolerance, end + 2. * tolerance);
}

/**
 * @brief Decomposes U strips then V patches and applies the default surface cache tolerances.
 * @param surface Source rational surface.
 * @param cells Reusable storage for terminal bounds.
 * @param normals Include angular bounds in the cached geometry.
 * @return True when all spans were processed.
 */
bool SurfaceCells(const Surface& surface, std::vector<SurfaceCell>& cells, bool normals) {
    cells.clear();
    const auto* net = surface.ControlNet();
    if (!net || std::ranges::any_of(net->controls_, [](const auto& h) { return h.w <= 0.; })) {
        return false;
    }
    const auto& [a, b] = net->basis_;
    const auto u = a.Range(), v = b.Range();
    const UV   start(u.x, v.x), end(u.y, v.y);
    Point      center;
    if (!TensorEvaluator::Position(*net, start + .5 * (end - start), center)) {
        return false;
    }
    double scale = 0.;
    for (auto uv :
         {start, end, start + UV(.9, .1) * (end - start), start + UV(.1, .9) * (end - start)}) {
        Point p;
        if (!TensorEvaluator::Position(*net, uv, p)) {
            return false;
        }
        scale += glm::length(p - center);
    }
    const bool   low   = a.Degree() <= 2 && b.Degree() <= 2;
    const double angle = 20. * std::numbers::pi / 180.;
    const UV     limits(
        scale / 2. / (low ? 15. : 40.), (low ? 2. * angle : angle) * 180. / std::numbers::pi);
    const unsigned width = a.Degree() + 1, height = b.Degree() + 1;
    const auto     source = [&](std::size_t i, std::size_t j) {
        return net->controls_[j * a.Count() + i];
    };
    BezierStack              stack;
    std::vector<Block>       blocks;
    std::vector<std::size_t> offsets{0};
    std::size_t              strips = 0;
    const auto               strip  = [&](UV x, std::span<const glm::dvec4> rows) {
        ++strips;
        const auto along = [&](std::size_t j, std::size_t i) { return rows[j * width + i]; };
        return BezierStrips(b, width, along, [&](UV y, std::span<const glm::dvec4> columns) {
            auto* patch = stack.Begin(x, y, width, height, columns);
            if (!Visit(*net, stack, 0, patch, nullptr, normals, limits, cells)) {
                return false;
            }
            const auto firstCell = offsets.back();
            Block      block{
                cells[firstCell].low_, cells[firstCell].high_, blocks.size(), blocks.size()};
            for (auto i = firstCell + 1; i < cells.size(); ++i) {
                block.low_  = glm::min(block.low_, cells[i].low_);
                block.high_ = glm::max(block.high_, cells[i].high_);
            }
            blocks.push_back(block);
            offsets.push_back(cells.size());
            return true;
        });
    };
    if (!BezierStrips(a, b.Count(), source, strip) || cells.empty()) {
        cells.clear();
        return false;
    }
    Order(blocks, strips, offsets, cells);
    return true;
}

}

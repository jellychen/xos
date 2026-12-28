/**
 * @file seam-probe.cc
 * @brief Evaluates exterior rays and competing planar intersections.
 * @details Adapted from NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "seam-probe.h"
#include "boundary.h"
#include "planar-seams.h"
#include "solid/curve/plane-section.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Returns a spatial segment in increasing coordinate order on coordinate axes.
 * @param seams Current spatial lines.
 * @param shell Candidate boundary.
 * @param edge Ordered uses of the line.
 * @return Start and end in native order.
 */
std::array<Point, 2>
Segment(const PlanarSeams& seams, const Boundary& shell, glm::uvec2 edge) noexcept {
    auto       pair = seams.Line(shell, edge);
    const auto d    = pair[1] - pair[0];
    if ((d.x == 0. && d.y == 0. && d.z < 0.) || (d.x == 0. && d.z == 0. && d.y < 0.) ||
        (d.y == 0. && d.z == 0. && d.x < 0.)) {
        std::swap(pair[0], pair[1]);
    }
    return pair;
}

/**
 * @brief Normalizes using the same component divisions as the reference solver.
 * @param vector Nonzero spatial direction.
 * @return Unit vector.
 */
Point Unit(Point vector) noexcept {
    return vector / glm::length(vector);
}
}

/**
 * @brief Evaluates the native interval with the parameter order of the region probe.
 * @param seams Resolved incident lines.
 * @param shell Candidate boundary.
 * @param edge Paired uses.
 * @param fraction Native relative abscissa.
 * @return World point on the selected line.
 */
Point SeamProbe::Sample(
    const PlanarSeams& seams,
    const Boundary&    shell,
    glm::uvec2         edge,
    double             fraction) noexcept {
    if (const auto* line = seams.Span(edge)) {
        const auto range = line->native_;
        return line->At(range.x + fraction * (range.y - range.x));
    }
    const auto [a, b] = Segment(seams, shell, edge);
    return a + (b - a) * fraction;
}

/**
 * @brief Caches the spatial line and parameter range across the five probes.
 * @param shell Candidate shell.
 * @param skipRaised Exclude enlarged edges during the second pass.
 * @return True when a finite target was found.
 */
bool SeamProbe::Nearest(const Boundary& shell, bool skipRaised) noexcept {
    const auto& seams = *shell.seams_;
    double      best  = std::numeric_limits<double>::infinity();
    for (const auto edge : shell.edges_) {
        if (skipRaised && seams.EdgeZone(edge) > 1.01 * ZoneTolerance()) {
            continue;
        }
        const auto consider = [&](Point point) {
            const auto   ray   = point - origin_;
            const double score = glm::dot(ray, ray);
            if (score < best) {
                best    = score;
                target_ = point;
                edge_   = edge;
            }
        };
        constexpr std::array fractions{.12345, .34567, .56789, .78912, .86571};
        if (const auto* line = seams.Span(edge)) {
            const auto range = line->native_;
            for (double f : fractions) {
                consider(line->At(range.x + f * (range.y - range.x)));
            }
        } else {
            const auto [a, b] = Segment(seams, shell, edge);
            const auto delta  = b - a;
            for (double f : fractions) {
                consider(a + delta * f);
            }
        }
    }
    return std::isfinite(best);
}

/**
 * @brief Reproduces the two direction normalizations of the primary exterior ray.
 * @return Direction of the finite line through the bounding sphere.
 */
Point SeamProbe::Direction() const noexcept {
    const auto center = bounds_[0] + .5 * (bounds_[1] - bounds_[0]);
    const auto vector = target_ - origin_;
    const auto end =
        origin_ + (2. * glm::distance(bounds_[1], center)) * (unit_ ? Unit(vector) : vector);
    return Unit(end - origin_);
}

/**
 * @brief Solves projected point minimization on a bounded straight line.
 * @param shell Candidate boundary.
 * @param direction Unit ray through the selected point.
 * @return First ray abscissa reported by the line solver.
 */
double SeamProbe::Distance(const Boundary& shell, Point direction) const noexcept {
    const auto& seams   = *shell.seams_;
    const auto [a, b]   = Segment(seams, shell, edge_);
    const double length = glm::length(b - a);
    if (!(length > 0.)) {
        return glm::distance(target_, origin_);
    }
    const SeamLine full{a, (b - a) / length, length, glm::dvec2(0., 1.), glm::dvec2(0., length)};
    const auto*    span       = seams.Span(edge_);
    const auto&    line       = span ? *span : full;
    const auto     interval   = line.native_;
    const double   width      = interval.y - interval.x;
    const auto     derivative = line.axis_ * line.scale_ * ((line.step_.y - line.step_.x) / width);
    const auto     project    = [&](Point value) {
        return glm::cross(glm::cross(direction, value), direction);
    };
    const auto tangent = project(derivative);
    const auto square  = glm::dot(tangent, tangent);
    if (!(square > 1.e-24)) {
        return glm::distance(target_, origin_);
    }
    const double norm  = std::sqrt(square);
    const auto   chord = b - a;
    const double closest =
        glm::clamp(glm::dot(origin_ - a, chord) / glm::dot(chord, chord), 0., 1.);
    /*
     * SmLocalSolve1d limits each Newton step even on a straight
     * segment. Re-evaluate after clipping so that the retained
     * abscissa is the first converged guess, before duplicate removal.
     */
    double       t     = interval.x + width * closest;
    const double limit = width * .08 + 1.e-12;
    for (unsigned iteration = 0; iteration < 100; ++iteration) {
        const auto delta    = project(line.At(t) - origin_);
        const auto function = glm::dot(delta, tangent) / norm;
        const auto residual = glm::dot(delta, delta);
        if (residual < 1.e-22 || std::abs(function) < 1.e-12 * std::sqrt(residual)) {
            break;
        }
        double step = -function / (square * norm / square);
        if (std::abs(step) > limit) {
            step = std::copysign(.99 * limit, step);
        }
        const double next = glm::clamp(t + step, interval.x, interval.y);
        if (next == t) {
            break;
        }
        t = next;
    }
    const auto hit = line.At(t) - origin_;
    return glm::dot(hit, direction) / glm::dot(direction, direction);
}

/**
 * @brief Replays the common branch of the two candidate faces in the spatial tree.
 * @param shell Original face insertion order and trim coordinates.
 * @param first Face that can update a line tolerance.
 * @param second Competing support at that line.
 * @return True when first precedes second in the local solver.
 */
bool SeamProbe::Before(const Boundary& shell, Index first, Index second) const {
    constexpr std::size_t kSplit = 10;
    if (shell.faces_.size() < kSplit) {
        return first > second;
    }
    auto low = bounds_[0] - 100. * ZoneTolerance(), high = bounds_[1] + 100. * ZoneTolerance();
    const auto padding = .15 * (high - low);
    low -= padding;
    high += padding;
    const double       threshold = glm::distance(high, low) / 100.;
    std::vector<Index> order(shell.faces_.size());
    std::iota(order.begin(), order.end(), 0u);
    const auto corners = shell.seams_->Corners();
    /*
     * Compare only the common path. Internal node objects are visited
     * before either child. Redistributing the linked list reverses its
     * initial insertion order whenever a leaf reaches the split limit.
     */
    while (order.size() >= kSplit && glm::distance(high, low) >= threshold) {
        const auto   size  = high - low;
        const int    axis  = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
        const double lower = low[axis] + .4545 * size[axis];
        const double upper = high[axis] - .4545 * size[axis];
        if (!(lower > low[axis] && upper < high[axis])) {
            break;
        }
        const auto branch = [&](Index id) {
            const auto& ring = shell.loops_[shell.faces_[id].first_];
            double      a = corners[ring.first_][axis], b = a;
            for (Index j = 1; j < ring.size_; ++j) {
                const double value = corners[ring.first_ + j][axis];
                a                  = std::min(a, value);
                b                  = std::max(b, value);
            }
            return b <= upper + 1.e-12 ? 1 : (a >= lower - 1.e-12 ? 2 : 0);
        };
        const int left = branch(first), right = branch(second);
        if (left != right) {
            return left < right;
        }
        std::reverse(order.begin(), order.begin() + kSplit);
        if (left == 0) {
            break;
        }
        std::erase_if(order, [&](Index face) { return branch(face) != left; });
        if (left == 1) {
            high[axis] = upper;
        } else {
            low[axis] = lower;
        }
    }
    return std::ranges::find(order, first) > std::ranges::find(order, second);
}

}

/**
 * @file stitch-weld.cc
 * @brief Splits straight free edges and welds coincident sheet vertices.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-stitch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Index = std::uint32_t;
using Ring  = std::vector<Index>;
using Point = glm::dvec3;
using Entry = std::pair<double, Index>;
using Order = std::vector<Entry>;
using Axes  = std::array<Order, 3>;

/**
 * @brief Retains the two parameters and the vertex tolerance transferred by a split.
 */
struct Cut {
    /**
     * @brief Analytic and native abscissas on the source line.
     */
    double step_;
    double native_;

    /**
     * @brief Radius inherited from the vertex that initiated this cut.
     */
    double radius_;
};

/**
 * @brief Selects the shortest sorted coordinate interval intersecting the expanded edge box.
 * @param axes Free vertices sorted along each coordinate.
 * @param low Lower bound.
 * @param high Upper bound.
 * @return Candidate range containing all possible drops.
 */
std::span<const Entry> Candidates(const Axes& axes, Point low, Point high) {
    std::span<const Entry> best;
    for (int k = 0; k < 3; ++k) {
        const auto& order = axes[k];
        const auto  first = std::lower_bound(order.begin(), order.end(), Entry{low[k], 0});
        const auto  end   = std::upper_bound(first, order.end(), Entry{high[k], UINT32_MAX});
        if (!k || std::size_t(end - first) < best.size()) {
            best = {first, end};
        }
        if (best.empty()) {
            break;
        }
    }
    return best;
}

/**
 * @brief Drops nearby boundary vertices onto straight free segments before pairing vertices.
 * @param work Candidate, extended only by interior splits.
 * @param axes Sorted initial free vertices.
 * @param ring Directed boundary to refine.
 * @param distance Current box expansion.
 * @param candidates Source vertex indices in original visitation order.
 * @param cuts Reusable pairs of analytic and native parameters.
 * @param buffer Reusable refined ring.
 * @return False on collapsed edges or excessive refinement.
 */
bool Split(
    PlanarStitch&     work,
    const Axes&       axes,
    Ring&             ring,
    double            distance,
    Ring&             candidates,
    std::vector<Cut>& cuts,
    Ring&             buffer) {
    const auto tol = std::max(distance, 2. * ZoneTolerance());
    buffer.clear();
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto a = ring[i], b = ring[(i + 1) % ring.size()];
        buffer.push_back(a);
        const auto face = work.edges_.at(PlanarStitch::Key(a, b)).first;
        if (face == UINT32_MAX) {
            continue;
        }

        /*
         * Axis-aligned box edges use increasing parameter order even on
         * opposite trims. Restore the face order after splitting.
         */
        const auto run      = work.points_[b] - work.points_[a];
        const bool backward = (run.y == 0. && run.z == 0. && run.x < 0.) ||
                              (run.x == 0. && run.z == 0. && run.y < 0.) ||
                              (run.x == 0. && run.y == 0. && run.z < 0.);
        const auto start = work.points_[backward ? b : a], end = work.points_[backward ? a : b],
                   delta    = end - start;
        const double length = glm::length(delta);
        if (!(length > 0.) || !std::isfinite(length)) {
            return false;
        }
        const auto   axis = delta / length;
        const double norm = glm::dot(axis, axis);
        const auto   low = glm::min(start, end) - distance, high = glm::max(start, end) + distance;
        candidates.clear();
        for (const auto& candidate : Candidates(axes, low, high)) {
            const auto j = candidate.second;
            if (j == a || j == b) {
                continue;
            }
            const auto p = work.points_[j];
            if (glm::any(glm::lessThan(p, low)) || glm::any(glm::greaterThan(p, high))) {
                continue;
            }

            const double parameter = glm::dot(p - start, axis) / norm;
            if (parameter > tol && length - parameter > tol &&
                glm::distance(start + axis * parameter, p) <= tol) {
                candidates.push_back(j);
            }
        }
        if (candidates.empty()) {
            continue;
        }

        /*
         * A split trims both copies of the bounded line. The next drop must
         * use the two parameter intervals of the remaining piece. Restore
         * source order after the spatial query, including coincident cuts.
         */
        std::ranges::sort(candidates);
        cuts.clear();
        const auto key      = std::pair{face, PlanarStitch::Key(a, b)};
        const auto existing = work.lines_.find(key);
        SeamLine   source{
            start, axis, length, {0.,     1.},
               {0., length}
        };
        if (existing != work.lines_.end()) {
            source = existing->second;
        }
        const bool flipped = glm::dot(source.axis_, run) < 0.;
        cuts.emplace_back(source.step_.x, source.native_.x, 0.);
        cuts.emplace_back(source.step_.y, source.native_.y, 0.);
        for (const auto j : candidates) {
            const double raw = glm::dot(work.points_[j] - source.origin_, source.axis_) /
                               glm::dot(source.axis_, source.axis_) / source.scale_;
            const auto right = std::ranges::lower_bound(cuts, raw, {}, &Cut::step_);
            if (right == cuts.end() || right == cuts.begin() || right->step_ == raw) {
                continue;
            }
            const double s0 = right[-1].step_, t0 = right[-1].native_;
            const double s1 = right->step_, t1 = right->native_;
            const double native = t0 + (raw - s0) / (s1 - s0) * (t1 - t0);
            if (!(native > t0 && native < t1)) {
                continue;
            }
            const double step  = s0 + (native - t0) / (t1 - t0) * (s1 - s0);
            const auto   point = source.origin_ + source.axis_ * (step * source.scale_);
            if (!(step > s0 && step < s1) ||
                glm::distance(point, source.origin_ + source.axis_ * (s0 * source.scale_)) <= tol ||
                glm::distance(point, source.origin_ + source.axis_ * (s1 * source.scale_)) <= tol) {
                continue;
            }
            if (cuts.size() >= 4097) {
                return false;
            }
            cuts.emplace(right, Cut{step, native, std::max(ZoneTolerance(), work.radii_[j])});
        }
        if (cuts.size() == 2) {
            continue;
        }
        if (existing != work.lines_.end()) {
            work.lines_.erase(existing);
        }
        const auto first    = buffer.size();
        Index      previous = flipped ? b : a;
        for (std::size_t k = 1; k < cuts.size(); ++k) {
            /*
             * The native interval survives the cut. Interpolating rounded
             * world endpoints would change evaluations inside the span.
             */
            const auto next = k + 1 < cuts.size() ? Index(work.points_.size()) : (flipped ? a : b);
            auto       line = source;
            line.step_      = {cuts[k - 1].step_, cuts[k].step_};
            line.native_    = {cuts[k - 1].native_, cuts[k].native_};
            work.lines_.emplace(std::pair{face, PlanarStitch::Key(previous, next)}, line);
            previous = next;
            if (k + 1 == cuts.size()) {
                break;
            }
            const auto point = source.origin_ + source.axis_ * (cuts[k].step_ * source.scale_);
            if (buffer.size() >= 4096 || work.points_.size() >= PlanarStitch::kMaxUses) {
                return false;
            }
            buffer.push_back(Index(work.points_.size()));
            work.points_.push_back(point);
            work.degree_.push_back(2);
            work.paired_.push_back(0);
            work.radii_.push_back(cuts[k].radius_);
        }
        if (flipped) {
            std::reverse(buffer.begin() + first, buffer.end());
        }
    }
    if (buffer.size() > 4096) {
        return false;
    }
    if (buffer.size() != ring.size()) {
        ring.swap(buffer);
    }
    return true;
}

/**
 * @brief Groups free vertices by the original unit diagonal projection, retaining higher valence.
 * @param work Local sheet geometry.
 * @param tolerance Effective pair distance.
 * @param ranks Receives the position of each vertex in the diagonal traversal.
 * @return Original vertex to retained vertex map.
 */
Ring Representatives(PlanarStitch& work, double tolerance, Ring& ranks) {
    const Point                                  diagonal(1. / std::sqrt(3.));
    std::vector<std::pair<double, std::int32_t>> order;
    double                                       peak = -std::numeric_limits<double>::infinity();
    order.reserve(work.points_.size());
    Ring parent(work.points_.size());
    std::iota(parent.begin(), parent.end(), Index(0));
    for (Index i = 0; i < parent.size(); ++i) {
        if (work.degree_[i]) {
            /*
             * SmStitch appends at the current maximum and inserts before
             * equal values elsewhere. Encode this tie order in a single sort.
             */
            const double projection = glm::dot(diagonal, work.points_[i]);
            const auto   id         = static_cast<std::int32_t>(i);
            order.emplace_back(projection, projection >= peak ? id : -id);
            peak = std::max(peak, projection);
        }
    }
    std::ranges::sort(order);
    ranks.resize(parent.size());
    Ring group;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto [d, key] = order[i];
        const auto seed     = Index(std::abs(key));
        ranks[seed]         = Index(i + 1);
        if (!work.degree_[seed]) {
            continue;
        }

        group.clear();
        auto keep   = seed;
        auto degree = work.degree_[seed];
        auto paired = work.paired_[seed];
        for (std::size_t j = i + 1; j < order.size() && order[j].first - d <= tolerance; ++j) {
            const auto id = Index(std::abs(order[j].second));
            if (!work.degree_[id] ||
                glm::distance(work.points_[seed], work.points_[id]) >= tolerance) {
                continue;
            }
            const double gap = glm::distance(work.points_[keep], work.points_[id]);
            if (gap > tolerance) {
                continue;
            }
            const bool replace = gap <= 10. * ZoneTolerance() ? work.degree_[id] > degree
                                                              : work.paired_[id] > paired;
            const auto lost    = replace ? keep : id;
            if (replace) {
                keep = id;
            }
            work.radii_[keep] = std::max(work.radii_[keep], gap + work.radii_[lost]);
            degree += work.degree_[id];
            paired += work.paired_[id];
            work.degree_[id] = 0;
            group.push_back(id);
        }
        parent[seed] = keep;
        for (auto id : group) {
            parent[id] = keep;
        }
    }
    return parent;
}
}

/**
 * @brief Splits free segments and merges coincident free vertices.
 * @param tolerance Current pass distance.
 * @return False on invalid or excessive subdivision.
 */
bool PlanarStitch::Weld(double tolerance) {
    Axes axes;
    if (points_.empty()) {
        return false;
    }
    bounds_.fill(points_.front());
    for (Index i = 0; i < points_.size(); ++i) {
        bounds_[0] = glm::min(bounds_[0], points_[i] - radii_[i]);
        bounds_[1] = glm::max(bounds_[1], points_[i] + radii_[i]);
        if (degree_[i]) {
            for (int k = 0; k < 3; ++k) {
                axes[k].emplace_back(points_[i][k], i);
            }
        }
    }
    bounds_[0] -= ZoneTolerance();
    bounds_[1] += ZoneTolerance();
    for (auto& order : axes) {
        std::ranges::sort(order);
    }
    Ring             candidates;
    std::vector<Cut> cuts;
    Ring             buffer;
    for (auto& face : faces_) {
        if (!Split(*this, axes, face.outer_, tolerance, candidates, cuts, buffer)) {
            return false;
        }
        for (auto& hole : face.holes_) {
            if (!Split(*this, axes, hole, tolerance, candidates, cuts, buffer)) {
                return false;
            }
        }
    }

    Ring       ranks;
    const auto parent = Representatives(*this, std::max(tolerance, 2. * ZoneTolerance()), ranks);
    Ring       compact(points_.size());
    Index      count = 0;
    for (Index i = 0; i < parent.size(); ++i) {
        if (parent[i] == i) {
            compact[i] = count++;
        }
    }
    if (!Remap(parent, compact, ranks)) {
        return false;
    }
    for (Index i = 0; i < parent.size(); ++i) {
        if (parent[i] == i) {
            points_[compact[i]] = points_[i];
            radii_[compact[i]]  = radii_[i];
        }
    }
    points_.resize(count);
    radii_.resize(count);
    return true;
}

}

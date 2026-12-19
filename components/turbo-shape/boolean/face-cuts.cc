/**
 * @file face-cuts.cc
 * @brief Intersects bounded planar polygons once per overlapping pair.
 */

#include "face-cuts.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace XOS::TS::Detail {
namespace {
using Vec = glm::dvec3;

/**
 * @brief Clips a line to the inward half spaces of a convex polygon.
 * @param mesh Source of the half spaces.
 * @param face Face defining the clip window.
 * @param start Line origin.
 * @param delta Line direction.
 * @param low Lower parameter, tightened in place.
 * @param high Upper parameter, tightened in place.
 * @return True when the clipped segment contains at least one point.
 */
bool Clip(
    const FaceIndex& mesh,
    unsigned         face,
    const Vec&       start,
    const Vec&       delta,
    double&          low,
    double&          high) {
    auto         loop     = mesh.Loop(face);
    auto         previous = mesh.Point(loop.back());
    const double scale    = glm::length(delta);
    for (auto i : loop) {
        const Vec    point  = mesh.Point(i);
        const Vec    inward = glm::cross(mesh.Normal(face), point - previous);
        const double offset = glm::dot(inward, start - previous);
        const double slope  = glm::dot(inward, delta);
        const double length = glm::length(inward);
        if (std::abs(slope) <= length * scale * 1e-14) {
            if (offset < -mesh.Tolerance() * length) {
                return false;
            }
        } else if (slope > 0) {
            low = std::max(low, -offset / slope);
        } else {
            high = std::min(high, -offset / slope);
        }
        if ((low - high) * scale > mesh.Tolerance()) {
            return false;
        }
        previous = point;
    }

    return true;
}

/**
 * @brief Projects the boundary.
 * @param a First operand.
 * @param f Face index.
 * @param b Second operand.
 * @param g Unsigned used for this operation.
 * @param cuts Cuts.
 */
void ProjectBoundary(const FaceIndex& a, unsigned f, const FaceIndex& b, unsigned g, Cuts& cuts) {
    auto loop     = a.Loop(f);
    int  previous = loop.back();
    auto start    = a.Point(previous);
    for (int id : loop) {
        const auto end   = a.Point(id);
        const auto delta = end - start;
        double     low = 0, high = 1;
        if (a.BoundaryEdge(f, previous, id) && Clip(b, g, start, delta, low, high)) {
            cuts[b.Parent(g)].push_back({start + delta * low, start + delta * high});
        }
        start    = end;
        previous = id;
    }
}

/**
 * @brief Computes cuts in the original polygon order for a contiguous range.
 * @param a First operand.
 * @param b Second operand.
 * @param begin First face of the left operand to examine.
 * @param end One past the final face of this range.
 * @param left Left cut segments.
 * @param right Right cut segments.
 */
void CutRange(
    const FaceIndex& a,
    const FaceIndex& b,
    unsigned         begin,
    unsigned         end,
    Cuts&            left,
    Cuts&            right) {
    const double eps = a.Tolerance();
    for (unsigned f = begin; f < end; ++f) {
        b.Tree().Overlap(a.Box(f), eps, [&](unsigned g) {
            if (!a.Box(f).Overlaps(b.Box(g), eps)) {
                return;
            }
            const auto& n        = a.Normal(f);
            const auto& m        = b.Normal(g);
            const Vec   cross    = glm::cross(n, m);
            const auto  squared  = glm::dot(cross, cross);
            const auto& base     = a.Point(a.Loop(f).front());
            const auto  distance = b.Distance(g, base);
            if (squared < 1e-24) {
                if (std::abs(distance) <= eps) {
                    ProjectBoundary(a, f, b, g, right);
                    ProjectBoundary(b, g, a, f, left);
                }

                return;
            }

            /*
             * Translate to the first plane before solving. Large world coordinates then
             * cancel before the division by the squared sine of the dihedral angle.
             */
            const Vec origin    = base - glm::cross(cross, n) * (distance / squared);
            const Vec direction = cross / std::sqrt(squared);
            double    low = -std::numeric_limits<double>::infinity(), high = -low;
            if (!Clip(a, f, origin, direction, low, high) ||
                !Clip(b, g, origin, direction, low, high)) {
                return;
            }
            const Vec start = origin + direction * low, finish = origin + direction * high,
                      mid = (start + finish) * 0.5;
            left[a.Parent(f)].push_back({start, finish, b.Locate(g, mid) > 0 ? m : Vec(0)});
            right[b.Parent(g)].push_back({start, finish, a.Locate(f, mid) > 0 ? n : Vec(0)});
        });
    }
}

/**
 * @brief Appends a range in encounter order, transferring unshared buckets directly.
 * @param target Previously collected cuts.
 * @param part Cuts owned by a completed range.
 */
void AppendCuts(Cuts& target, Cuts& part) {
    target.merge(part);
    for (auto& [face, cuts] : part) {
        auto& list = target.at(face);
        list.insert(
            list.end(), std::make_move_iterator(cuts.begin()), std::make_move_iterator(cuts.end()));
    }
}
}

/**
 * @brief Partitions large broad-phase queries without concurrently mutating either output map.
 * @param a Source faces queried in increasing order.
 * @param b Indexed operand.
 * @param left Cuts on the source.
 * @param right Cuts on the indexed operand.
 */
void Intersections(const FaceIndex& a, const FaceIndex& b, Cuts& left, Cuts& right) {
    constexpr size_t kGrain  = 1024;
    const auto       count   = static_cast<unsigned>(a.Count());
    const size_t     workers = std::min<size_t>(Base::Concurrency(), count / kGrain);
    if (workers < 2) {
        CutRange(a, b, 0, count, left, right);
        return;
    }

    std::vector<std::pair<Cuts, Cuts>> parts(workers);
    Base::ParallelFor(workers, 1, [&](size_t i) {
        const auto begin = static_cast<unsigned>(uint64_t(count) * i / workers);
        const auto end   = static_cast<unsigned>(uint64_t(count) * (i + 1) / workers);
        CutRange(a, b, begin, end, parts[i].first, parts[i].second);
    });
    for (auto& [first, second] : parts) {
        AppendCuts(left, first);
        AppendCuts(right, second);
    }
}
}

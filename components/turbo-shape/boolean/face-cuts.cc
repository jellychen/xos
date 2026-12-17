/**
 * @file face-cuts.cc
 * @brief Intersects bounded planar polygons once per overlapping pair.
 */

#include "face-cuts.h"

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
}

/**
 * @brief Finds intersections between the supplied geometric elements.
 * @param a First operand.
 * @param b Second operand.
 * @param left Left.
 * @param right Right.
 */
void Intersections(const FaceIndex& a, const FaceIndex& b, Cuts& left, Cuts& right) {
    const double eps = a.Tolerance();
    for (unsigned f = 0; f < a.Count(); ++f) {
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
}

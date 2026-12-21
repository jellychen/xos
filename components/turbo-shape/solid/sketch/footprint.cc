/**
 * @file footprint.cc
 * @brief Tests whether a sketch path enters material through a planar profile.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "footprint.h"

#include "arc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using UV = glm::dvec2;

/**
 * @brief Tests point inclusion using a half-open horizontal ray.
 * @param loop Implicitly closed corners.
 * @param p Query point.
 * @return Parity of rightward crossings.
 */
bool Contains(SketchLoop loop, UV p) noexcept {
    bool inside = false;
    if (!loop.empty()) {
        auto a = loop.front();
        for (std::size_t i = 1; i <= loop.size(); ++i) {
            const auto b = i == loop.size() ? loop.front() : loop[i];
            if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (p.y - a.y) / (b.y - a.y) * (b.x - a.x)) {
                inside = !inside;
            }
            a = b;
        }
    }
    return inside;
}

/**
 * @brief Tests the union of outer loops after subtracting each region's holes.
 * @param regions Borrowed loop groups.
 * @param p Query point.
 * @return True inside any material region.
 */
bool Held(std::span<const SketchRegion> regions, UV p) noexcept {
    for (auto region : regions) {
        if (!region.empty() && Contains(region.front(), p) &&
            std::none_of(region.begin() + 1, region.end(), [&](SketchLoop loop) {
                return Contains(loop, p);
            })) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tests strict clearance from every finite boundary segment.
 * @param edges Borrowed boundary pairs.
 * @param p Test position.
 * @param margin Required separation.
 * @return True when no segment reaches the clearance disk.
 */
bool Clear(std::span<const PlanarLine> edges, UV p, double margin) noexcept {
    for (const auto& edge : edges) {
        const UV     d      = edge[1] - edge[0];
        const double length = glm::dot(d, d);
        const double t = length > 0. ? std::clamp(glm::dot(p - edge[0], d) / length, 0., 1.) : 0.;
        if (!(glm::distance(p, edge[0] + t * d) > margin)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Distinguishes a complete thin-wall crossing from a path hugging the outline.
 * @param run Consecutive interior intervals between two exterior samples.
 * @param regions Material regions.
 * @param edges All boundary edges.
 * @return True when the midpoint clears a quarter of the traversed length.
 */
bool Crosses(
    std::span<const PlanarLine>   run,
    std::span<const SketchRegion> regions,
    std::span<const PlanarLine>   edges) noexcept {
    double length = 0.;
    for (const auto& interval : run) {
        length += glm::distance(interval[0], interval[1]);
    }
    double left = length * .5;
    for (const auto& interval : run) {
        const auto step = glm::distance(interval[0], interval[1]);
        if (left <= step) {
            const auto p =
                step > 0. ? interval[0] + (interval[1] - interval[0]) * (left / step) : interval[0];
            return Held(regions, p) && Clear(edges, p, std::max(length * .25, 1.e-9));
        }
        left -= step;
    }
    return false;
}

}

/**
 * @brief Checks whether a polyline passes through material, including a wall thinner than the
 * margin.
 * @param path Ordered sketch points, optionally returning to the start.
 * @param regions Outer loops and holes borrowed for this call.
 * @param margin Nonnegative clearance and path closure tolerance.
 * @return True for an interior witness or a complete thin-wall crossing.
 */
bool PathRunsInside(
    std::span<const glm::dvec2>   path,
    std::span<const SketchRegion> regions,
    double                        margin) {
    const auto finite = [](UV p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (path.empty() || !(margin >= 0. && std::isfinite(margin)) ||
        !std::all_of(path.begin(), path.end(), finite)) {
        return false;
    }
    std::size_t total = 0;
    for (auto region : regions) {
        for (auto loop : region) {
            if (loop.size() > (std::numeric_limits<std::size_t>::max() - 2) / 2 - total) {
                return false;
            }
            total += loop.size();
        }
    }
    if (!total) {
        return false;
    }

    /*
     * Keep typical sketch rectangles and their cuts in local storage. Fall
     * back to owned buffers once per path for more detailed profiles.
     */
    constexpr std::size_t               kLocalEdges = 24;
    std::array<PlanarLine, kLocalEdges> localEdges;
    std::vector<PlanarLine>             extraEdges;
    if (total > kLocalEdges) {
        extraEdges.resize(total);
    }
    std::span<PlanarLine> edges(total > kLocalEdges ? extraEdges.data() : localEdges.data(), total);
    std::size_t           index = 0;
    for (auto region : regions) {
        for (auto loop : region) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                if (!finite(loop[i])) {
                    return false;
                }
                edges[index++] = {loop[i], i + 1 < loop.size() ? loop[i + 1] : loop.front()};
            }
        }
    }
    if (path.size() == 1) {
        return Held(regions, path.front()) && Clear(edges, path.front(), margin);
    }

    /*
     * Split at supporting-line crossings and at projections of loop vertices.
     * Retain coincident cuts because their boundary classification can end a run.
     */
    const bool              closed  = glm::distance(path.front(), path.back()) <= margin;
    bool                    outside = false;
    std::vector<PlanarLine> run, prefix;
    std::array<double, 2 * kLocalEdges + 2> localCuts;
    std::vector<double>                     extraCuts;
    if (total > kLocalEdges) {
        extraCuts.resize(2 * total + 2);
    }
    std::span<double> cuts(
        total > kLocalEdges ? extraCuts.data() : localCuts.data(), 2 * total + 2);
    for (std::size_t i = 1; i < path.size(); ++i) {
        const auto   p = path[i - 1], r = path[i] - p;
        const double squared = glm::dot(r, r);
        std::size_t  count   = 2;
        cuts[0]              = 0.;
        cuts[1]              = 1.;
        const auto cut       = [&](double t) {
            if (t >= 0. && t <= 1.) {
                cuts[count++] = t;
            }
        };
        for (const auto& edge : edges) {
            const UV     s = edge[1] - edge[0], o = edge[0] - p;
            const double det = r.x * s.y - r.y * s.x;
            if (det != 0.) {
                cut((o.x * s.y - o.y * s.x) / det);
            }
            if (squared > 0.) {
                cut(glm::dot(o, r) / squared);
            }
        }
        std::sort(cuts.begin(), cuts.begin() + count);
        auto a = p;
        for (std::size_t j = 1; j < count; ++j) {
            const auto b = p + r * cuts[j], mid = (a + b) * .5;
            if (Held(regions, mid)) {
                if (Clear(edges, mid, margin)) {
                    return true;
                }
                if (outside || closed) {
                    run.push_back({a, b});
                }
            } else {
                if (outside && !run.empty() && Crosses(run, regions, edges)) {
                    return true;
                }
                if (!outside && closed) {
                    prefix.swap(run);
                }
                outside = true;
                run.clear();
            }
            a = b;
        }
    }

    /*
     * Only a closed path joins its final interior interval to the first.
     * A path entirely within the margin has no pair of crossings.
     */
    if (!closed || !outside) {
        return false;
    }
    run.insert(run.end(), prefix.begin(), prefix.end());
    return Crosses(run, regions, edges);
}

}

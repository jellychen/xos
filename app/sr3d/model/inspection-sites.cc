/**
 * @file inspection-sites.cc
 * @brief Convert doctor indices to drawing guides independent of mesh lifetime.
 */
#include "inspection-sites.h"
#include "cage.h"
#include "soup/doctor/report.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Limit memory for damaged scans without truncating the reported problem counts.
 * The entries are drawn from across each source list, not only the first mesh region.
 */
constexpr std::size_t kLimit = 8192;

/**
 * @brief Capture an indexed vertex when it has finite coordinates.
 * @param site Result under construction.
 * @param world Immutable input coordinates.
 * @param id Doctor vertex number.
 * @return True when the vertex could be marked.
 */
bool Vertex(InspectionSite& site, const Cage& world, std::uint32_t id) {
    if (id >= world.points_.size() || site.count_ >= site.points_.size()) {
        return false;
    }
    const auto& p = world.points_[id];
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        return false;
    }
    site.points_[site.count_++] = {p.x, p.y, p.z};
    return true;
}

/**
 * @brief Keep an entire polygon or a single center, never connect unrelated corners.
 * @param site Output with room for one or two polygons.
 * @param world Mesh whose face indices match the report.
 * @param id Source polygon number.
 * @param capacity Number of available point slots for this polygon.
 * @return True if a valid source feature was found.
 */
bool Ring(InspectionSite& site, const Cage& world, std::uint32_t id, std::size_t capacity) {
    if (std::size_t(id) + 1 >= world.offsets_.size()) {
        return false;
    }
    const auto ring = world.Face(id);
    if (ring.size() > capacity) {
        const auto center = world.FaceCenter(id);
        if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z)) {
            return false;
        }
        site.points_[site.count_++] = {center.x, center.y, center.z};
        return true;
    }
    for (const auto vertex : ring) {
        if (!Vertex(site, world, vertex)) {
            return false;
        }
    }
    return !ring.empty();
}

/**
 * @brief Trace every simple boundary cycle or keep the report at edge granularity.
 * @param world Evaluated source positions in world millimeters.
 * @param edges All open edges from one complete inspection.
 * @param loops Receives the ordered guides only when every edge belongs to one cycle.
 * @param stop Cancellation token for this worker.
 * @return False on incomplete, ambiguous, invalid or over-budget connectivity.
 */
[[nodiscard]] bool GroupOpenings(
    const Cage&                           world,
    std::span<const TS::SoupDoctor::Edge> edges,
    std::vector<InspectionSite>&          loops,
    std::stop_token                       stop) {
    /*
     * A sampled edge set cannot certify a loop. Bound temporary indexing and the
     * total number of retained boundary vertices independently of the mesh size.
     */
    static_assert(kLimit <= std::numeric_limits<std::uint16_t>::max());
    if (edges.size() < 3 || edges.size() > kLimit || stop.stop_requested()) {
        return false;
    }

    /*
     * Sort endpoint slots by source vertex. Opposite slots on an edge differ by
     * one bit. Pairing slots at each vertex works even before winding is corrected.
     */
    std::vector<std::array<std::uint32_t, 2>> endpoints;
    endpoints.reserve(edges.size() * 2);
    for (const auto& edge : edges) {
        const auto [a, b] = edge;
        if (a >= world.points_.size() || b >= world.points_.size() ||
            world.points_[a] == world.points_[b]) {
            return false;
        }
        endpoints.push_back({a, static_cast<std::uint32_t>(endpoints.size())});
        endpoints.push_back({b, static_cast<std::uint32_t>(endpoints.size())});
    }
    std::ranges::sort(endpoints);
    std::vector<std::uint32_t> adjacent(endpoints.size());
    for (std::size_t i = 0; i < endpoints.size(); i += 2) {
        const auto [vertex, a] = endpoints[i];
        const auto [other, b]  = endpoints[i + 1];
        if (vertex != other || (i && endpoints[i - 1][0] == vertex)) {
            return false;
        }
        adjacent[a] = b;
        adjacent[b] = a;
    }

    /*
     * Visiting both slots marks an edge regardless of traversal direction. With
     * exactly two slots per vertex each connected component closes at its seed.
     * Start with slot zero of a directed doctor edge so the resulting rim preserves
     * source winding for local patching, even if the remaining edges are unordered.
     */
    constexpr auto                     kVisited = std::numeric_limits<std::uint32_t>::max();
    std::vector<InspectionSite>        verified;
    std::vector<InspectionSite::Point> path;
    std::vector<std::uint32_t>         ids;
    for (std::uint32_t seed = 0; seed < adjacent.size(); seed += 2) {
        if (adjacent[seed] == kVisited) {
            continue;
        }
        path.clear();
        ids.clear();
        auto slot = seed;
        do {
            const auto next = adjacent[slot ^ 1];
            if (next == kVisited || stop.stop_requested()) {
                return false;
            }
            const auto id = edges[slot / 2][slot & 1];
            ids.push_back(id);
            const auto& p = world.points_[id];
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return false;
            }
            path.push_back({p.x, p.y, p.z});
            adjacent[slot] = adjacent[slot ^ 1] = kVisited;
            slot                                = next;
        } while (slot != seed);

        /*
         * Duplicate edges produce a two-slot cycle. Never publish partial counts
         * if even one component cannot represent a simple opening.
         */
        if (path.size() < 3) {
            return false;
        }
        /*
         * A longest chord is invariant under rigid rotation. Restrict the exact
         * measurement to the bounded, validated cycles on this worker.
         */
        double squared = 0.;
        for (std::size_t i = 1; i < path.size(); ++i) {
            if (stop.stop_requested()) {
                return false;
            }
            for (std::size_t j = 0; j < i; ++j) {
                const double x = double(path[i][0]) - path[j][0];
                const double y = double(path[i][1]) - path[j][1];
                const double z = double(path[i][2]) - path[j][2];
                squared        = std::max(squared, x * x + y * y + z * z);
            }
        }
        auto& site     = verified.emplace_back();
        site.diameter_ = std::sqrt(squared);
        site.rim_      = std::make_shared<const std::vector<std::uint32_t>>(std::move(ids));
        site.first_ = site.count_ = static_cast<std::uint16_t>(path.size());
        if (path.size() <= site.points_.size()) {
            std::ranges::copy(path, site.points_.begin());
        } else {
            site.boundary_ =
                std::make_shared<const std::vector<InspectionSite::Point>>(std::move(path));
        }
    }
    loops = std::move(verified);
    return true;
}

}

/**
 * @brief Resolve locations while the positions and source numbering are still identical.
 * @param world Evaluated source in world millimeters.
 * @param report Original doctor findings, including proven partial results.
 * @param openings Receives the number of verified boundary loops or zero when uncertain.
 * @param stop Cancellation of the current worker ticket.
 * @return A bounded immutable set without a retained mesh or a borrowed doctor report.
 */
std::shared_ptr<const InspectionSites> LocateSites(
    const Cage&                   world,
    const TS::SoupDoctor::Report& report,
    std::size_t&                  openings,
    std::stop_token               stop) {
    openings = 0;
    if (!report.valid_ || stop.stop_requested()) {
        return {};
    }
    auto       sites   = std::make_shared<InspectionSites>();
    const auto collect = [&](int row, const auto& source, const auto& append) {
        auto&      result = (*sites)[row];
        const auto count  = std::min(kLimit - result.size(), source.size());
        result.reserve(result.size() + count);
        for (std::size_t i = 0; i < count && !stop.stop_requested(); ++i) {
            InspectionSite site;
            const auto     index = count < 2 ? 0 : i * (source.size() - 1) / (count - 1);
            if (append(site, source[index])) {
                if (!site.first_) {
                    site.first_ = site.count_;
                }
                result.push_back(site);
            }
        }
    };
    const auto edge = [&](InspectionSite& site, const TS::SoupDoctor::Edge& pair) {
        return Vertex(site, world, pair[0]) && Vertex(site, world, pair[1]);
    };
    const auto point = [&](InspectionSite& site, auto id) { return Vertex(site, world, id); };
    const auto face  = [&](InspectionSite& site, auto id) { return Ring(site, world, id, 8); };
    collect(0, report.non_manifold_edges_, edge);
    collect(0, report.non_manifold_vertices_, point);
    collect(0, report.inconsistent_edges_, edge);
    collect(0, report.degenerate_edges_, edge);
    collect(0, report.degenerate_faces_, face);
    collect(0, report.duplicate_faces_, face);
    collect(0, report.reversed_faces_, face);
    collect(0, report.isolated_vertices_, point);
    collect(0, report.coincident_vertices_, point);
    collect(0, report.zero_volume_shells_, face);
    collect(0, report.unresolved_faces_, face);
    const bool grouped =
        report.complete_ && GroupOpenings(world, report.open_edges_, (*sites)[1], stop);
    if (!grouped) {
        collect(1, report.open_edges_, edge);
    }
    collect(2, report.intersections_, [&](InspectionSite& site, const auto& group) {
        if (group.pairs_.empty()) {
            return !group.faces_.empty() && face(site, group.faces_.front());
        }
        const auto [a, b] = group.pairs_.front();
        if (a == b) {
            return face(site, a);
        }
        if (!Ring(site, world, a, 4)) {
            return false;
        }
        site.first_ = site.count_;
        return Ring(site, world, b, 4);
    });
    /*
     * Input index zero is often a nearly collapsed element. Enter each category on
     * its most legible feature and retain the source order around the cycle.
     */
    const auto span = [](const InspectionSite& site) {
        const auto [a, b] = site.Bounds();
        return std::max({b[0] - a[0], b[1] - a[1], b[2] - a[2]});
    };
    for (auto& group : *sites) {
        if (stop.stop_requested()) {
            return {};
        }
        if (group.size() > 1) {
            /*
             * Measure each boundary once. Recomputing the best bounds on every
             * comparison makes one long boundary next to many tiny ones costly.
             */
            auto first  = group.begin();
            auto extent = span(*first);
            for (auto item = first + 1; item != group.end(); ++item) {
                const auto current = span(*item);
                if (current > extent) {
                    extent = current;
                    first  = item;
                }
            }
            std::rotate(group.begin(), first, group.end());
        }
    }
    openings = grouped ? (*sites)[1].size() : 0;
    return sites;
}

}

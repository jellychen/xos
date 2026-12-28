/**
 * @file degeneracy.cc
 * @brief Measures original polygon defects and certifies redundant strips against intact sides.
 */

#include "degeneracy.h"

#include "repair.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace XOS::TS::SoupDoctor {
namespace {

/**
 * @brief Encodes the exact undirected source side independently of incident winding.
 * @param a First vertex.
 * @param b Second vertex.
 * @return Packed ordered endpoints.
 */
uint64_t SideKey(uint32_t a, uint32_t b) {
    return (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

/**
 * @brief Verifies a collapsed strip lies entirely on a single measured segment.
 * @param points Original single-precision coordinates.
 * @param ring Validated source vertex ids.
 * @param length Maximum transverse distance in model units.
 * @return The spanning side, or no value for a point, fold or unsupported shape.
 */
std::optional<uint64_t>
SpanSide(std::span<const glm::vec3> points, std::span<const uint32_t> ring, double length) {
    /*
     * Two farthest-point sweeps find the extremes of a collinear chain.
     * Test every point against the bounded segment, including the ends.
     */
    const auto farthest = [&](uint32_t origin) {
        const Detail::Point start = points[origin];
        return *std::ranges::max_element(ring, {}, [&](uint32_t vertex) {
            return Math::Nearest::Squared(Detail::Point(points[vertex]) - start);
        });
    };
    const auto          a       = farthest(ring.front());
    const auto          b       = farthest(a);
    const Detail::Point origin  = points[a];
    const auto          axis    = Detail::Point(points[b]) - origin;
    const double        squared = glm::dot(axis, axis);
    if (squared <= length * length) {
        return {};
    }
    for (auto vertex : ring) {
        const auto delta    = Detail::Point(points[vertex]) - origin;
        const auto distance = glm::dot(axis, delta);
        if (distance < 0. || distance > squared ||
            Math::Nearest::Squared(glm::cross(axis, delta)) > squared * length * length) {
            return {};
        }
    }
    return SideKey(a, b);
}

}

/**
 * @brief Measures original rings without requiring a triangulation of damaged faces.
 * @param soup Source buffers, with optional index and UV padding.
 * @param map Import used for per-component thresholds, or null for unorientable input.
 * @param options Absolute and relative defect limits.
 * @param report Receives sorted selections in original numbering.
 * @param slivers Optional original face ids proven redundant against two retained faces.
 * @return False on any invalid range, coordinate or index.
 */
bool Detail::MeasureDegeneracies(
    const Soup&            soup,
    const PolygonMap*      map,
    const Options&         options,
    Report&                report,
    std::vector<uint32_t>* slivers) {
    const auto points  = soup.Vertices().View();
    const auto indices = soup.FacesIndices().View();
    const auto sizes   = soup.FacesVerticesCount().View();
    const auto starts  = soup.FacesVerticesStart().View();
    if (!map) {
        PolygonMap layout;
        if (!layout.ReadLayout(soup)) {
            return false;
        }
    }

    /*
     * A readable stream may contain empty rings or repeated vertices. Only
     * inspect the declared corners, never unused index slots between faces.
     */
    auto&                                      edges = report.degenerate_edges_;
    auto&                                      faces = report.degenerate_faces_;
    std::vector<std::pair<uint32_t, uint64_t>> candidates;
    size_t                                     cursor = 0, owner = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto first = starts.empty() ? cursor : starts[face];
        cursor           = first + sizes[face];
        const auto ring  = indices.subspan(first, sizes[face]);
        if (ring.empty()) {
            faces.push_back(face);
            continue;
        }

        /*
         * Imported components already have independent scales. A discarded
         * ring without a component uses its own extent, never a distant part.
         */
        double floor = options.minimum_length_;
        if (map && owner < map->source_faces_.size() && map->source_faces_[owner] == face) {
            floor = map->Length(map->polygons_[owner++].ring_.front());
        } else {
            Bounds box;
            for (auto v : ring) {
                if (v >= points.size()) {
                    return false;
                }
                box.Extend(points[v]);
            }
            floor =
                std::max(floor, options.relative_tolerance_ * glm::length(box.high_ - box.low_));
        }

        const auto  squared     = floor * floor;
        const auto  minimumArea = std::max(options.minimum_area_, .5 * squared);
        const Point origin      = points[ring.front()];
        Point       area(0);
        double      longest   = 0;
        bool        collapsed = ring.size() < 3;
        for (size_t i = 0; i < ring.size(); ++i) {
            const auto  a = ring[i], b = ring[i + 1 == ring.size() ? 0 : i + 1];
            const Point start = points[a], end = points[b];
            const auto  distance = Math::Nearest::Squared(start - end);
            if (distance <= squared) {
                edges.push_back({std::min(a, b), std::max(a, b)});
                collapsed = true;
            }
            if (ring.size() >= 3 && b == ring[i == 0 ? ring.size() - 1 : i - 1]) {
                collapsed = true;
            }
            area += glm::cross(start - origin, end - origin);
            longest = std::max(longest, distance);
        }
        const bool thin =
            glm::dot(area, area) <= std::max(4 * minimumArea * minimumArea, squared * longest);
        if (thin || collapsed) {
            faces.push_back(face);
        }
        if (slivers && thin && ring.size() >= 3) {
            if (const auto side = SpanSide(points, ring, floor)) {
                candidates.emplace_back(face, *side);
            }
        }
    }

    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    std::ranges::sort(faces);
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    if (candidates.empty()) {
        return true;
    }

    /*
     * A strip may be removed only over a side already paired in opposite
     * directions by sound polygons. No inferred cap is needed at that side.
     */
    std::unordered_map<uint64_t, unsigned> uses;
    uses.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        uses.try_emplace(candidate.second, 0);
    }
    cursor     = 0;
    size_t bad = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto first = starts.empty() ? cursor : starts[face];
        cursor           = first + sizes[face];
        if (bad < faces.size() && faces[bad] == face) {
            ++bad;
            continue;
        }
        const auto ring = indices.subspan(first, sizes[face]);
        auto       a    = ring.back();
        for (auto b : ring) {
            const auto found = uses.find(SideKey(a, b));
            if (found != uses.end()) {
                const unsigned bit  = a < b ? 1u : 2u;
                auto&          mask = found->second;
                mask |= mask & bit ? 4u : bit;
            }
            a = b;
        }
    }
    for (const auto& [face, side] : candidates) {
        if (uses.at(side) == 3) {
            slivers->push_back(face);
        }
    }
    return true;
}

/**
 * @brief Snaps single-use polygon samples to adjacent shared vertices before a retry.
 * @param source Original validated layout and indices.
 * @param scan Sorted short sides and affected faces in original numbering.
 * @param options Fidelity limits, including protected source faces.
 * @param restored Private buffer, possibly containing reordered contour rings.
 * @return Count of redundant samples merged into measured vertices.
 */
size_t Detail::SnapSamples(
    const Soup&    source,
    const Report&  scan,
    const Options& options,
    Soup&          restored) {
    const auto& edges = scan.degenerate_edges_;
    if (edges.empty()) {
        return 0;
    }

    /*
     * A split fan loses the original vertex incidence. Count before
     * orientation, saturating at two, and ignore index padding.
     */
    const auto           sizes   = source.FacesVerticesCount().View();
    const auto           starts  = source.FacesVerticesStart().View();
    const auto           indices = source.FacesIndices().View();
    const auto           points  = source.Vertices().View();
    std::vector<uint8_t> uses(points.size());
    size_t               cursor = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto first = starts.empty() ? cursor : starts[face];
        cursor           = first + sizes[face];
        for (auto vertex : indices.subspan(first, sizes[face])) {
            if (uses[vertex] < 2) {
                ++uses[vertex];
            }
        }
    }

    /*
     * Only merge an unshared extra corner with a measured neighbor.
     * Neither endpoint can become part of a transitive contraction.
     * Matching UVs preserve the chart even across the ring seam.
     */
    const auto        limit = options.max_deviation_ * options.max_deviation_;
    const auto        uv    = source.FacesVerticesUv().View();
    std::vector<bool> locked;
    if (!options.protected_faces_.empty()) {
        locked.resize(sizes.size());
        for (auto face : options.protected_faces_) {
            locked[face] = true;
        }
    }

    size_t snapped = 0, bad = 0;
    cursor = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto count = sizes[face];
        const auto first = starts.empty() ? cursor : starts[face];
        const auto chart = uv.size() == indices.size() ? first : cursor;
        cursor += count;
        if (bad == scan.degenerate_faces_.size()) {
            break;
        }
        if (face != scan.degenerate_faces_[bad]) {
            continue;
        }
        ++bad;
        if (count < 4 || (!locked.empty() && locked[face])) {
            continue;
        }
        const auto ring = indices.subspan(first, count);
        for (size_t i = 0; i < count; ++i) {
            const auto j = i + 1 == count ? 0 : i + 1;
            const auto a = ring[i], b = ring[j];
            if (uses[a] == uses[b] ||
                !std::ranges::binary_search(edges, Edge{std::min(a, b), std::max(a, b)}) ||
                Math::Nearest::Squared(Point(points[a]) - Point(points[b])) > limit) {
                continue;
            }
            const auto sample = uses[a] == 1 ? i : j;
            const auto anchor = sample == i ? j : i;
            if (!restored.FacesCount()) {
                restored = source;
            }
            if (restored.FacesIndices()[first + sample] != ring[sample] ||
                restored.FacesIndices()[first + anchor] != ring[anchor]) {
                continue;
            }
            restored.FacesIndices()[first + sample] = ring[anchor];
            if (!uv.empty()) {
                restored.FacesVerticesUv()[chart + sample] = uv[chart + anchor];
            }
            ++snapped;
        }
    }
    return snapped;
}

/**
 * @brief Returns source selections without paying for a contact tree or modifying the mesh.
 * @param soup Original geometry.
 * @param edges Sorted undirected short sides.
 * @param faces Sorted degenerate source faces.
 * @param options Model-space tolerances.
 * @return True for a completed measurement, false for an unreadable input.
 * @throws std::invalid_argument For invalid tolerances.
 */
bool FindDegeneracies(
    const Soup&            soup,
    std::vector<Edge>&     edges,
    std::vector<uint32_t>& faces,
    const Options&         options) {
    Detail::Validate(options);
    edges.clear();
    faces.clear();
    Detail::PolygonMap map;
    Report             report;
    const bool         built = map.Build(soup, report, options);
    if (!Detail::MeasureDegeneracies(soup, built ? &map : nullptr, options, report)) {
        return false;
    }
    edges = std::move(report.degenerate_edges_);
    faces = std::move(report.degenerate_faces_);
    return true;
}

}

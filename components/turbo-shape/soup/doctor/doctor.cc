/**
 * @file doctor.cc
 * @brief Diagnoses original polygon numbers and commits only independently verified solid repairs.
 */

#include "doctor.h"

#include "degeneracy.h"
#include "repair.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace XOS::TS::SoupDoctor {
namespace Detail {

/**
 * @brief Rejects invalid tolerances even before an empty model is inspected.
 * @param options Thresholds supplied by the caller.
 * @throws std::invalid_argument For incompatible distance values.
 */
void Validate(const Options& options) {
    for (double x :
         {options.minimum_length_,
          options.minimum_area_,
          options.relative_tolerance_,
          options.stitch_distance_,
          options.max_local_motion_}) {
        if (!std::isfinite(x) || x < 0) {
            throw std::invalid_argument("Invalid Soup repair tolerance");
        }
    }
    if (!std::isfinite(options.contact_clearance_) || !(options.max_deviation_ >= 0)) {
        throw std::invalid_argument("Invalid Soup preservation limit");
    }
}

/**
 * @brief Finds distinct vertex ids with equal coordinates, including signed zeros.
 * @param soup Model with finite positions.
 * @param report Receives sorted source ids.
 */
void Coincidences(const Soup& soup, Report& report) {
    const auto        points   = soup.Vertices().View();
    const auto        capacity = std::bit_ceil(points.size() + points.size() / 2 + 1);
    Arena             scratch(capacity * sizeof(uint32_t));
    Ring              order(capacity, UINT32_MAX, scratch.Resource());
    std::vector<bool> repeated;

    /*
     * Positions are finite. Normalize signed zero only for addressing and
     * compare all three coordinates before accepting an exact duplicate.
     */
    const auto address = [&](const glm::vec3& p) {
        uint64_t key = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const uint32_t word = p[i] == 0.f ? 0 : std::bit_cast<uint32_t>(p[i]);
            key                 = (key ^ word) * 0x9e3779b97f4a7c15ULL;
            key ^= key >> 32;
        }
        return key & (capacity - 1);
    };

    constexpr size_t kMaxProbes = 64;
    size_t           id         = 0;
    for (; id < points.size(); ++id) {
        auto   slot   = address(points[id]);
        size_t probes = 0;
        while (order[slot] != UINT32_MAX && points[order[slot]] != points[id] &&
               probes < kMaxProbes) {
            slot = (slot + 1) & (capacity - 1);
            ++probes;
        }
        if (probes == kMaxProbes) {
            break;
        }
        if (order[slot] == UINT32_MAX) {
            order[slot] = static_cast<uint32_t>(id);
        } else {
            if (repeated.empty()) {
                repeated.resize(points.size());
            }
            repeated[order[slot]] = true;
            repeated[id]          = true;
        }
    }
    auto& hits = report.coincident_vertices_;
    if (id == points.size()) {
        for (uint32_t i = 0; i < repeated.size(); ++i) {
            if (repeated[i]) {
                hits.push_back(i);
            }
        }
        return;
    }

    /*
     * Bound the cost of clustered keys. Reuse the table for the original
     * comparison sort, discarding the partial classification above.
     */
    order.resize(points.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        const auto p = points[a], q = points[b];
        return p.x != q.x ? p.x < q.x : p.y != q.y ? p.y < q.y : p.z < q.z;
    });
    for (size_t i = 1; i < order.size(); ++i) {
        if (points[order[i]] == points[order[i - 1]]) {
            if (hits.empty() || hits.back() != order[i - 1]) {
                hits.push_back(order[i - 1]);
            }
            hits.push_back(order[i]);
        }
    }
    std::sort(hits.begin(), hits.end());
}

}

namespace {

/**
 * @brief Maps geometric diagnostics back to original vertex and polygon slots.
 * @param map Initial working topology.
 * @param scan Contacts and degenerate elements in temporary numbering.
 * @param report Original input selections.
 */
void Translate(const Detail::PolygonMap& map, Report& scan, Report& report) {
    const auto copy = [&](auto& ids, const auto& faces) {
        for (auto face : faces) {
            ids.push_back(map.source_faces_[face]);
        }
    };
    report.complete_ =
        scan.complete_ && report.duplicate_faces_.empty() && report.degenerate_faces_.empty();
    for (auto e : scan.degenerate_edges_) {
        const auto a = map.source_vertices_[e[0]], b = map.source_vertices_[e[1]];
        report.degenerate_edges_.push_back({std::min(a, b), std::max(a, b)});
    }
    /*
     * A self-loop may have been recorded while compacting a repeated corner.
     * Preserve it alongside short geometric edges from the working mesh.
     */
    auto& edges = report.degenerate_edges_;
    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    copy(report.degenerate_faces_, scan.degenerate_faces_);
    copy(report.unresolved_faces_, scan.unresolved_faces_);
    copy(report.reversed_faces_, scan.reversed_faces_);
    copy(report.zero_volume_shells_, scan.zero_volume_shells_);
    auto& bad = report.degenerate_faces_;
    std::ranges::sort(bad);
    bad.erase(std::unique(bad.begin(), bad.end()), bad.end());
    report.intersections_ = std::move(scan.intersections_);
    for (auto& group : report.intersections_) {
        for (auto& face : group.faces_) {
            face = map.source_faces_[face];
        }
        for (auto& pair : group.pairs_) {
            for (auto& face : pair) {
                face = map.source_faces_[face];
            }
        }
    }
}

/**
 * @brief Audits original buffers independently of temporary orientation and fan splitting.
 * @param soup Original polygon soup.
 * @param map Candidate with source provenance.
 * @param report Original connectivity defects.
 */
void Audit(const Soup& soup, const Detail::PolygonMap& map, Report& report) {
    report.manifold_   = IsManifold(soup) && report.duplicate_faces_.empty();
    report.watertight_ = report.manifold_ && report.open_edges_.empty();
    Detail::Coincidences(soup, report);
    Detail::Geometry geometry;
    Report           scan;
    scan.complete_ = geometry.Build(map, scan);
    if (scan.complete_ && report.watertight_ && scan.intersections_.empty()) {
        geometry.Orientation(scan);
    }
    Translate(map, scan, report);
}

}

/**
 * @brief Checks oriented fans on the original buffers.
 * @param soup Read-only input.
 * @return True for an open or closed manifold.
 */
bool IsManifold(const Soup& soup) {
    return soup.IsManifoldSurface();
}

/**
 * @brief Checks closed topology independently of global intersections.
 * @param soup Read-only input.
 * @return True for closed oriented fans.
 */
bool IsWatertight(const Soup& soup) {
    return soup.IsManifoldSurface(true);
}

/**
 * @brief Stops at the first confirmed contact.
 * @param soup Read-only input.
 * @return Incomplete if any part of the input could not be classified.
 */
IntersectionStatus CheckSelfIntersections(const Soup& soup) {
    Detail::PolygonMap map;
    Report             report;
    if (!map.Build(soup, report, {})) {
        return IntersectionStatus::INCOMPLETE;
    }
    Detail::Geometry geometry;
    const bool       complete = geometry.Build(map, report, Detail::ContactQuery::FIRST);
    if (!report.intersections_.empty()) {
        return IntersectionStatus::INTERSECTING;
    }
    return complete && report.duplicate_faces_.empty() && report.degenerate_faces_.empty()
               ? IntersectionStatus::CLEAR
               : IntersectionStatus::INCOMPLETE;
}

/**
 * @brief Enumerates contact regions using original face ids.
 * @param soup Read-only polygon buffers.
 * @param groups Destination for face ids and pairs.
 * @return Clear, intersecting or incomplete for omitted polygons.
 */
IntersectionStatus FindSelfIntersections(const Soup& soup, std::vector<IntersectionGroup>& groups) {
    /*
     * Use the same contact scan and source translation as Inspect, skipping unrelated
     * vertex coincidence, manifold, containment and volume audits.
     */
    Detail::PolygonMap map;
    Report             report;
    if (!map.Build(soup, report, {})) {
        groups.clear();
        return IntersectionStatus::INCOMPLETE;
    }

    Detail::Geometry geometry;
    Report           scan;
    scan.complete_ = geometry.Build(map, scan);
    Translate(map, scan, report);
    groups = std::move(report.intersections_);
    if (!report.complete_) {
        return IntersectionStatus::INCOMPLETE;
    }
    return groups.empty() ? IntersectionStatus::CLEAR : IntersectionStatus::INTERSECTING;
}

/**
 * @brief Selects each original polygon involved in any confirmed contact once.
 * @param soup Read-only polygon buffers.
 * @param faces Replaced with sorted, unique polygon ids, including any confirmed partial hits.
 * @return Clear, intersecting or incomplete if some polygons could not be tested.
 */
IntersectionStatus FindSelfIntersectingFaces(const Soup& soup, std::vector<uint32_t>& faces) {
    /*
     * A single source polygon may occur in several disjoint contact regions.
     */
    std::vector<IntersectionGroup> groups;
    const auto                     status = FindSelfIntersections(soup, groups);
    faces.clear();
    for (const auto& group : groups) {
        faces.insert(faces.end(), group.faces_.begin(), group.faces_.end());
    }
    std::ranges::sort(faces);
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    return status;
}

/**
 * @brief Inspects the input without replacing or normalizing its stored topology.
 * @param soup Original packed polygons.
 * @param options Model tolerances.
 * @return Selections referring to the original version.
 * @throws std::invalid_argument For invalid thresholds.
 */
Report Inspect(const Soup& soup, const Options& options) {
    Detail::Validate(options);
    Report             report;
    Detail::PolygonMap map;
    const bool         built = map.Build(soup, report, options);
    if (built) {
        Audit(soup, map, report);
    }
    /*
     * Missing and compacted rings must remain selectable even when no
     * triangle of that original face reached the contact index.
     */
    if (!built || report.HasDegeneracies() || !report.duplicate_faces_.empty()) {
        if (!Detail::MeasureDegeneracies(soup, built ? &map : nullptr, options, report)) {
            report.valid_ = false;
        }
    }
    report.details_ = {};
    return report;
}

/**
 * @brief Executes edits in private storage and verifies the final float representation.
 * @param soup User-owned model, unchanged on failure.
 * @param options Tolerances, protected polygons and geometric budget.
 * @param remaining Optional report for the version still held by the caller.
 * @return True only when the retained model passes the solid audit.
 * @throws std::invalid_argument For invalid tolerances.
 */
bool Repair(Soup& soup, const Options& options, Report* remaining) {
    return Pipeline{}.Run(soup, options, remaining);
}

}

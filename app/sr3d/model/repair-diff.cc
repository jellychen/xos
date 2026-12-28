/**
 * @file repair-diff.cc
 * @brief Extract only the affected surface and perimeter on the geometry worker.
 */
#include "repair-diff.h"
#include "topology.h"
#include "components/nerion/scene/geometry.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Extract the perimeter of the inferred patches, dropping shared diagonals.
 * @param cage Checked candidate in the mesh child's local coordinate system.
 * @param faces Valid post-repair polygon indices supplied by the repair worker.
 * @return Shared line buffer, or null for a patch without a boundary.
 */
std::shared_ptr<const Nerion::Geometry> PatchBoundary(const Cage& cage, const PartIds& faces) {
    /*
     * Gather only patch edges. A full mesh adjacency table would be expensive for
     * a small repair on a dense scan. Undirected keys also cover mirrored objects.
     */
    PartIds edges;
    edges.reserve(faces.size() * 3);
    for (const auto face : faces) {
        const auto ring = cage.Face(face);
        for (std::size_t i = 0; i < ring.size(); ++i) {
            edges.push_back(EdgeId(ring[i], ring[(i + 1) % ring.size()]));
        }
    }
    std::sort(edges.begin(), edges.end());

    /*
     * Only edges appearing once separate a patch from existing geometry.
     * Decode those endpoints in the same coordinate frame as the tint.
     */
    const auto point = [&](std::uint32_t index) {
        const auto& p = cage.points_[index];
        return Nerion::Vec3{p.x, p.y, p.z};
    };
    std::vector<Nerion::LineSegment> segments;
    for (std::size_t first = 0; first < edges.size();) {
        const auto key  = edges[first];
        auto       next = first + 1;
        while (next < edges.size() && edges[next] == key) {
            ++next;
        }
        if (next == first + 1) {
            segments.push_back({point(key >> 32), point(static_cast<std::uint32_t>(key))});
        }
        first = next;
    }
    return segments.empty() ? nullptr : std::make_shared<Nerion::Geometry>(std::move(segments));
}

/**
 * @brief Reject incompatible face numbering before looking up perimeter indices.
 * @param cage Object-local polygon buffer.
 * @param ids Source or destination indices for that buffer.
 * @return True when the entire highlight can be shown faithfully.
 */
bool ValidFaces(const Cage& cage, std::span<const std::uint32_t> ids) {
    return !ids.empty() && !cage.offsets_.empty() &&
           std::ranges::all_of(ids, [&](auto id) { return id < cage.offsets_.size() - 1; });
}

}

std::shared_ptr<const RepairDiff> BuildRepairDiff(
    const Cage&                    original,
    const Cage&                    repaired,
    std::span<const std::uint32_t> changed,
    std::span<const std::uint32_t> inferred,
    std::stop_token                stop) {
    auto diff = std::make_shared<RepairDiff>();
    if (!stop.stop_requested() && ValidFaces(repaired, inferred)) {
        const PartIds faces(inferred.begin(), inferred.end());
        diff->surface_ = HighlightFaces(repaired, faces);
        if (!stop.stop_requested()) {
            diff->rim_ = PatchBoundary(repaired, faces);
        }
    }
    if (!stop.stop_requested() && ValidFaces(original, changed)) {
        diff->source_ = HighlightFaces(original, PartIds(changed.begin(), changed.end()));
    }
    if (stop.stop_requested() || (!diff->surface_ && !diff->rim_ && !diff->source_)) {
        return {};
    }
    return diff;
}

}

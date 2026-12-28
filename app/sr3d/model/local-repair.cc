/**
 * @file local-repair.cc
 * @brief Stage isolated changes without welding or rewriting surviving polygons.
 */
#include "local-repair.h"
#include "collapsed-triangle.h"
#include "project-part.h"
#include "repair-diff.h"
#include "tessellate.h"
#include "topology.h"
#include "soup/doctor/components.h"

#include <algorithm>
#include <glm/matrix.hpp>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {
using Ring = std::vector<std::uint32_t>;

/**
 * @brief Check source identity against the exact ordered world-space coordinates.
 * @param part Immutable working snapshot.
 * @param site Verified loop from the original inspection.
 * @return False if a previous diagnosis refers to different vertex data.
 */
bool Matches(const ProjectPart& part, const InspectionSite& site) {
    const auto points = site.Points();
    if (!site.rim_ || points.size() < 3 || points.size() != site.rim_->size()) {
        return false;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto id = (*site.rim_)[i];
        if (id >= part.cage_->points_.size()) {
            return false;
        }
        const auto p = part.world_ * glm::vec4(part.cage_->points_[id], 1);
        if (points[i] != InspectionSite::Point{p.x, p.y, p.z}) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tessellate a single polygon using the same diagonal policy as the viewport.
 * @param cage Detached output. Original vertex and polygon indices stay intact.
 * @param ring Consistently oriented source vertex ids.
 * @param faces Accumulator of new output polygon ids.
 * @return False for a partial or invalid triangulation.
 */
bool AppendCap(Cage& cage, const Ring& ring, Ring& faces) {
    Cage patch;
    patch.points_.reserve(ring.size());
    patch.corners_.reserve(ring.size());
    for (const auto id : ring) {
        patch.corners_.push_back(patch.points_.size());
        patch.points_.push_back(cage.points_[id]);
    }
    patch.offsets_.push_back(ring.size());
    TS::SoupTrianglesIndicesContainer triangles;
    if (!Tessellate(patch, triangles)) {
        return false;
    }
    const std::span ids{triangles.Indices().Data(), triangles.Indices().Count()};
    if (ids.size() != 3 * (ring.size() - 2)) {
        return false;
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] >= ring.size()) {
            return false;
        }
        cage.corners_.push_back(ring[ids[i]]);
        if (i % 3 == 2) {
            faces.push_back(cage.offsets_.size() - 1);
            cage.offsets_.push_back(cage.corners_.size());
        }
    }
    return true;
}
}

/**
 * @brief Restrict removal to exact local coincidences and independently inspect the result.
 * @param part Immutable source snapshot, including its world transform.
 * @param source Incomplete report from the same work session.
 * @param stop Current worker ticket.
 * @return Draft only if the remaining faces all participated in a new inspection.
 */
Inspection PreviewCleanup(
    const ProjectPart& part,
    const Inspection&  source,
    std::stop_token    stop) {
    if (source.candidate_ || stop.stop_requested()) {
        return {};
    }
    if (!source.CanCleanCollapsed() || !CanFilterTriangles(part)) {
        return source;
    }
    const auto& input = *part.cage_;
    if (input.points_.size() >= UINT32_MAX || input.offsets_.size() < 3 ||
        input.offsets_.front() != 0 ||
        input.offsets_.back() != input.corners_.size() ||
        source.collapsed_ >= input.offsets_.size() - 1) {
        return source;
    }

    /*
     * Deleting a seam triangle alone would expose its two nonzero sides. Collapse only
     * the zero-length edges of the rejected rings. A global weld could join nearby shells.
     */
    auto cage = std::make_shared<Cage>();
    cage->corners_.reserve(input.corners_.size());
    cage->offsets_.reserve(input.offsets_.size() - source.collapsed_);
    TS::SoupDoctor::Detail::Components endpoints(input.points_.size());
    constexpr auto                     kOrphan = UINT32_MAX;
    Ring                               mapping(input.points_.size(), 0);
    std::size_t                        removed = 0;
    for (std::size_t i = 1; i < input.offsets_.size(); ++i) {
        const auto start = input.offsets_[i - 1];
        const auto end   = input.offsets_[i];
        if (stop.stop_requested() || end > input.corners_.size() || end < start || end - start < 3) {
            return source;
        }
        const auto ring = input.Face(i - 1);
        for (const auto id : ring) {
            if (id >= mapping.size()) {
                return source;
            }
        }
        if (HasCoincidentCorners(input, i - 1)) {
            ++removed;
            for (std::size_t edge = 0; edge < 3; ++edge) {
                const auto a = ring[edge];
                const auto b = ring[(edge + 1) % 3];
                mapping[a]   = kOrphan;
                if (input.points_[a] == input.points_[b]) {
                    endpoints.Join(a, b);
                }
            }
            continue;
        }
        cage->corners_.insert(cage->corners_.end(), ring.begin(), ring.end());
        cage->offsets_.push_back(static_cast<std::uint32_t>(cage->corners_.size()));
    }
    if (removed != source.collapsed_ || cage->corners_.empty() || stop.stop_requested()) {
        return source;
    }
    /*
     * Resolve after all unions, including chains traversed in reverse face order. Retain
     * the original vertex order, unrelated loose points and the winding of each survivor.
     */
    for (auto& id : cage->corners_) {
        id          = endpoints.Find(id);
        mapping[id] = 0;
    }
    cage->points_.reserve(input.points_.size());
    for (std::size_t i = 0; i < mapping.size(); ++i) {
        if (mapping[i] != kOrphan) {
            mapping[i] = static_cast<std::uint32_t>(cage->points_.size());
            cage->points_.push_back(input.points_[i]);
        }
    }
    for (auto& id : cage->corners_) {
        id = mapping[id];
    }

    /*
     * A complete scan may still identify real holes and contacts. Keep those findings
     * for the user and never claim that a coverage repair made the mesh printable.
     */
    auto check  = part;
    check.cage_ = cage;
    check.version_.reset();
    auto after = InspectPart(check, false, false, stop);
    if (!after.complete_ || after.open_ > source.open_ || after.topology_ > source.topology_ ||
        stop.stop_requested()) {
        return source;
    }
    auto        result = source;
    MeshRequest display;
    display.smooth_   = part.version_ && part.version_->smooth_;
    result.candidate_ = EvaluateMesh(cage, display, stop);
    if (!result.candidate_ || stop.stop_requested()) {
        return source;
    }
    result.changed_   = removed;
    result.rechecked_ = std::make_shared<Inspection>(std::move(after));
    return result;
}

Inspection PatchOpenings(
    const ProjectPart& part,
    const Inspection&  source,
    const RepairPlan&  plan,
    std::size_t        current,
    std::stop_token    stop) {
    if (source.candidate_) {
        return {};
    }
    if (!source.CanPatch() || !part.cage_ || part.cage_->channels_ || part.locked_ ||
        part.generator_ || stop.stop_requested() ||
        (part.version_ &&
         (part.version_->tiles_ || part.version_->level_ || part.version_->levels_))) {
        return source;
    }

    /*
     * Each cycle starts on the doctor's directed source edge. A cap must oppose
     * that direction. AppendWorld already reversed the polygons for a reflection.
     * This avoids searching the whole mesh to recover incident edges.
     */
    const auto        reverse = glm::determinant(part.world_) > 0;
    const auto        sites   = source.Sites(1);
    std::vector<Ring> rings;
    std::size_t       edges = 0;
    for (std::size_t i = 0; i < sites.size(); ++i) {
        if (!plan.Includes(i, current, sites[i].diameter_)) {
            continue;
        }
        if (!Matches(part, sites[i]) || stop.stop_requested()) {
            return source;
        }
        auto& ring = rings.emplace_back(*sites[i].rim_);
        if (reverse) {
            std::reverse(ring.begin() + 1, ring.end());
        }
        edges += ring.size();
    }
    if (rings.empty() || edges > source.open_) {
        return source;
    }

    const auto  extra = edges - 2 * rings.size();
    const auto& input = *part.cage_;
    if (input.corners_.size() + extra * 3 > UINT32_MAX || stop.stop_requested()) {
        return source;
    }
    // Allocate the final sizes once. Extending a copy would double its large index buffers.
    auto cage     = std::make_shared<Cage>();
    cage->points_ = input.points_;
    cage->corners_.reserve(input.corners_.size() + 3 * extra);
    cage->corners_.assign(input.corners_.begin(), input.corners_.end());
    cage->offsets_.reserve(input.offsets_.size() + extra);
    cage->offsets_.assign(input.offsets_.begin(), input.offsets_.end());
    Ring faces;
    faces.reserve(extra);
    for (const auto& ring : rings) {
        if (stop.stop_requested() || !AppendCap(*cage, ring, faces)) {
            return source;
        }
    }

    // Each triangle is additive. Any new defect or unexpected boundary rejects the entire draft.
    ProjectPart check = part;
    check.version_.reset();
    check.cage_ = cage;
    auto after  = InspectPart(check, false, false, stop);
    if (stop.stop_requested() || !after.complete_ || after.topology_ || after.crossings_ ||
        after.open_ != source.open_ - edges || after.openings_ != source.openings_ - rings.size() ||
        (!after.clean_ && !after.CanPatch())) {
        return source;
    }
    auto result       = source;
    result.candidate_ = EvaluateMesh(cage, {}, stop);
    if (!result.candidate_ || stop.stop_requested()) {
        return source;
    }
    result.rechecked_      = std::make_shared<Inspection>(std::move(after));
    result.difference_     = BuildRepairDiff(input, *cage, {}, faces, stop);
    result.inferred_faces_ = std::make_shared<const Ring>(std::move(faces));
    return stop.stop_requested() ? source : result;
}
}

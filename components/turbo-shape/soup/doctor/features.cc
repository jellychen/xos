/**
 * @file features.cc
 * @brief Checks local feature motion and global support before losing vertex provenance.
 */

#include "repair.h"
#include "closure-plan.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Certifies material occupancy at design points before releasing the candidate BVH.
 * @param geometry Closed, intersection-free candidate.
 * @param map Vertex thresholds in the same working numbering.
 * @param samples Points supplied by the caller in model units.
 * @param solid Required material state.
 * @param failed Receives indices of ambiguous or misclassified points.
 * @return True only when all three ray directions agree away from the surface.
 */
bool CheckSamples(
    const Geometry&        geometry,
    const PolygonMap&      map,
    std::span<const Point> samples,
    bool                   solid,
    std::vector<size_t>&   failed) {
    if (samples.empty()) {
        return true;
    }

    /*
     * A boundary sample has no well-defined material side. Query with the
     * largest relevant radius and filter each triangle at its own scale.
     */
    const double radius = map.lengths_.empty()
                              ? map.length_
                              : std::max(map.length_, *std::ranges::max_element(map.lengths_));
    for (size_t i = 0; i < samples.size(); ++i) {
        const auto& point = samples[i];
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            failed.push_back(i);
            continue;
        }
        bool   contact = false;
        Bounds box;
        box.Extend(point);
        geometry.tree_.Overlap(box, radius, [&](uint32_t id) {
            const auto tri    = geometry.Get(id);
            const auto near   = Math::Nearest::OnTriangle(point, tri[0], tri[1], tri[2]);
            const auto length = map.Length(geometry.triangles_[id].vertices_[0]);
            contact |= Math::Nearest::Squared(near - point) <= length * length;
        });
        for (unsigned axis = 0; !contact && axis < 3; ++axis) {
            contact = geometry.Inside(point, UINT32_MAX, {}, false, axis) != solid;
        }
        if (contact) {
            failed.push_back(i);
        }
    }
    return failed.empty();
}

/**
 * @brief Limits drift of surviving edges and the six outer support planes before publication.
 * @param source Input with the original measurements.
 * @param map Oriented candidate using the original vertex provenance.
 * @param options Local motion fraction and explicit length budgets.
 * @param details Receives the worst deviations, also on a rejected edit.
 * @param guidance Optional support points added by a private closure policy.
 * @return True when surviving features and global extents meet the requested bounds.
 */
bool PreservesFeatures(
    const Soup&        source,
    const PolygonMap&  map,
    const Options&     options,
    RepairDetails&     details,
    const ClosurePlan* guidance) {
    if (options.require_measured_surface_ && details.inferred_surface_) {
        return false;
    }

    /*
     * A cavity adds no global support. The material classifier handles its
     * sign separately. Ignore unused source slots and unused working points.
     */
    const auto points  = source.Vertices().View();
    const auto starts  = source.FacesVerticesStart().View();
    const auto sizes   = source.FacesVerticesCount().View();
    const auto indices = source.FacesIndices().View();
    Bounds     before, after;
    size_t     cursor = 0;
    for (size_t face = 0; face < sizes.size(); ++face) {
        const auto first = starts.empty() ? cursor : starts[face];
        for (auto v : indices.subspan(first, sizes[face])) {
            before.Extend(points[v]);
        }
        cursor = first + sizes[face];
    }
    for (const auto& polygon : map.polygons_) {
        auto previous = polygon.ring_.back();
        for (auto vertex : polygon.ring_) {
            after.Extend(map.points_[vertex]);
            const auto a = map.source_vertices_[previous];
            const auto b = map.source_vertices_[vertex];
            if (a != UINT32_MAX && b != UINT32_MAX &&
                (points[a] != map.points_[previous] || points[b] != map.points_[vertex])) {
                const auto length = glm::distance(Point(points[a]), Point(points[b]));
                if (length > map.length_) {
                    const auto motion = std::max(
                        glm::distance(Point(points[a]), Point(map.points_[previous])),
                        glm::distance(Point(points[b]), Point(map.points_[vertex])));
                    details.max_local_motion_ =
                        std::max(details.max_local_motion_, motion / length);
                }
            }
            previous = vertex;
        }
    }
    /*
     * A requested peak deliberately extends the design envelope. Its exact
     * incident triangles must already have passed the guidance audit. The
     * user's absolute distance limit still compares against the raw input.
     */
    if (guidance) {
        for (const auto& tip : guidance->tips_) {
            before.Extend(tip);
        }
    }
    const auto change =
        glm::max(glm::abs(before.low_ - after.low_), glm::abs(before.high_ - after.high_));
    details.support_deviation_ = std::max({change.x, change.y, change.z});
    if (details.max_local_motion_ > options.max_local_motion_) {
        return false;
    }

    /*
     * Explicit removal of whole components may shrink the bounds. Genuine
     * seam and fan edits may move a support plane by their verified distance.
     */
    const auto limit =
        std::max({4 * map.length_, options.stitch_distance_, details.max_displacement_});
    return details.discarded_components_ || details.support_deviation_ <= limit;
}

}

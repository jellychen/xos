/**
 * @file footprint.h
 * @brief Resolves mirror copies, falloff and surface measurements for a single brush sample.
 */

#ifndef TS_SCULPTER_STROKE_FOOTPRINT_H
#define TS_SCULPTER_STROKE_FOOTPRINT_H

#include "sculpter/brushes/brush.h"
#include "blocks.h"
#include "path-fan.h"
#include "scratch.h"
#include <limits>
#include "weight.h"
#include "sample.h"
#include "sculpter/session/mask.h"
#include "sculpter/spatial/tree.h"

#include <glm/vec2.hpp>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>
#include <cstdint>
#include <vector>
#include <memory>
#include <stop_token>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Normalizes a direction without creating NaNs at cancelling fans.
 * @param value Accumulated vector.
 * @return Unit direction or zero if there is no usable direction.
 */
[[nodiscard]] inline glm::dvec3 BrushUnit(const glm::dvec3& value) noexcept {
    const double length = glm::length(value);
    return length > 0 && std::isfinite(length) ? value / length : glm::dvec3(0.0);
}

/**
 * @brief Caches a vertex's immutable input for all reflected brush evaluations.
 */
struct Hit {
    /**
     * @brief Live slot in the source mesh.
     */
    Surface::Vertex vertex_;

    /**
     * @brief Original location, area-weighted normal and Laplacian in model space.
     */
    glm::dvec3 point_{0.0}, normal_{0.0}, relaxation_{0.0};

    /**
     * @brief Strength per reflected sphere before normalization in overlaps.
     */
    std::array<double, 8> weights_{};

    /**
     * @brief Sum for blending directions and maximum for limiting total intensity.
     */
    double sum_ = 0.0, peak_ = 0.0;

    /**
     * @brief Unprotected fraction of this vertex.
     */
    double freedom_ = 1.0;

    /**
     * @brief Displacement accumulated independently before any mesh write.
     */
    glm::dvec3 delta_{0.0};
};

/**
 * @brief Owns the scratch buffers for one query and reuses capacity across samples.
 */
class Footprint final {
public:

    /**
     * @brief Computes the union of reflected brush hits and fits one shared area plane.
     * @param mesh Read-only mesh used by every worker.
     * @param tree Point partition matching the mesh.
     * @param brush Stroke parameters.
     * @param sample Pressure and hit in object coordinates.
     * @param refinement Gather edge candidates before measuring a refined surface.
     * @param reference Optional positions and normals at stroke start.
     * @param stop Signals that workers can abandon this footprint without a fallback gather.
     * @return True for an effective footprint or a density query between coarse vertices.
     */
    [[nodiscard]] bool Prepare(
        const SculptMesh&      mesh,
        const VertexTree&      tree,
        const Brush&           brush,
        const Sample&          sample,
        bool                   refinement = false,
        const SculptMesh*      reference  = nullptr,
        const std::stop_token& stop       = {});

    /**
     * @brief Evaluates all mirror weights for a vertex, midpoint or face center.
     * @param point Query position in model space.
     * @param copy Reflection index in the current sample.
     * @return Radial weight before pressure and masking.
     */
    [[nodiscard]] double Weight(const glm::dvec3& point, size_t copy) const noexcept;

    /**
     * @brief Reflects an individual direction with the same weighting used for positions.
     * @param hit Vertex with at least one active reflection.
     * @param direction Vector in the original brush frame.
     * @return Feathered vector in the model frame.
     */
    [[nodiscard]] glm::dvec3 Reflect(const Hit& hit, const glm::dvec3& direction) const noexcept;

    /**
     * @brief Local settings and hit for the current dab.
     */
    Brush brush_;
    /**
     * @brief Mask behavior frozen at stroke start.
     */
    MaskMode mask_mode_ = MaskMode::PROTECT;

    /**
     * @brief Computes the unprotected fraction under the current selection rule.
     * @param weight Vertex mask value, zero if the column is absent.
     * @return A multiplier in the inclusive unit interval.
     */
    [[nodiscard]] double Freedom(double weight) const noexcept;
    Sample               sample_;

    /**
     * @brief Mirror signs and centers in model space, including the unreflected sample.
     */
    std::array<glm::dvec3, 8> signs_, centers_;

    /**
     * @brief Number of populated entries in the mirror tables.
     */
    size_t count_ = 0;

    /**
     * @brief Try to certify all candidates with real edge paths to the hit face.
     * @param mesh Immutable surface used by the connected brush.
     * @param budget Maximum permitted path length.
     * @param stop Abandon the proof before the next mirror starts.
     * @return False if the query was cancelled or an exact traversal is still needed.
     */
    [[nodiscard]] bool
    ProvePaths(const SculptMesh& mesh, double budget, const std::stop_token& stop = {});

    std::vector<PathFan> fans_;
    std::vector<double>  costs_;

    /**
     * @brief Retain only vertices reachable from their own mirror's seed.
     * @param mesh Immutable geometry used for both distances and bounds.
     * @param tree Spatial index corresponding to mesh.
     * @param radius Brush radius in model units.
     * @param stop Abort between waves and leave the scratch ready for another query.
     */
    void LimitToSurface(
        const SculptMesh&      mesh,
        const VertexTree&      tree,
        double                 radius,
        const std::stop_token& stop = {});
    /** @brief Membership bits used by midpoint refinement before a second gather. */
    Scratch<std::uint8_t> reachable_;
    Scratch<double>       distances_{std::numeric_limits<double>::infinity()};
    std::vector<unsigned> touched_;

    /**
     * @brief Unit area normal and plane offset relative to the brush center.
     */
    glm::dvec3 normal_{0.0};
    double     plane_ = 0.0;

    /**
     * @brief Stroke-local tilt in radians, projected tip axis and fitted side slopes.
     */
    double tilt_ = 0.0;
    /** @brief Stroke-local clay pressure, primed with zero so the front builds gradually. */
    std::array<double, 10> pressures_{};
    size_t                 pressure_index_ = 0;
    double                 stabilized_     = 0.;
    glm::dvec3             view_{0.0};
    double                 scrape_angle_ = 0.;
    glm::dvec2             slopes_{0.0};

    /**
     * @brief Accepted hit list, independent of the order of worker execution.
     */
    std::vector<Hit> hits_;

    BlockSet blocks_;

    /** @brief Adjacent stamps can share normals on the immutable stroke-start surface. */
    std::vector<DrawHit> draw_, previous_draw_;

    /** @brief Matching rings kept separate from the high-frequency weight stream. */
    std::vector<DrawFan> draw_fans_, previous_fans_;

    /**
     * @brief Last stamp slot per vertex, checked against the previous hit's identity.
     * Stale entries need no sweep on a miss, a tool change or the start of a new stroke.
     */
    Scratch<std::uint32_t> draw_slots_{std::numeric_limits<std::uint32_t>::max()};

    /**
     * @brief Find a complete fan in the most recent compact Draw sample.
     * @param vertex Live handle on the stroke's fixed topology.
     * @return Borrowed ring or null when the full mesh must be traversed.
     */
    [[nodiscard]] const DrawFan* CachedFan(Surface::Vertex vertex) const noexcept {
        if (draw_.empty() || vertex.Index() >= draw_slots_.Size()) {
            return nullptr;
        }
        const auto i = draw_slots_.Get(vertex.Index());
        return i < draw_.size() && draw_[i].vertex_ == vertex && draw_fans_[i].count_
                   ? &draw_fans_[i]
                   : nullptr;
    }

    /**
     * @brief Query scratch retained by the session, never by a history version.
     */
    std::vector<VertexTree::Candidate> candidates_;
    std::vector<size_t>                visited_;

    /**
     * @brief Changed vertices and a sparse bitset for parallel incident-face ownership.
     */
    std::vector<Surface::Vertex> changed_;
    std::vector<std::uint64_t>   changed_bits_;

    /**
     * @brief Longest squared side of the newly formed local patch.
     */
    double longest_squared_ = 0.0;

private:

    /**
     * @brief Evaluate spatial blocks without retaining a partially built patch.
     * @param mesh Current positions for falloff.
     * @param start Immutable positions at the start of the brush gesture.
     * @param tree Spatial ordering for the same mesh.
     * @param stop Cancellation is checked before each block.
     * @return True only when all blocks are ready to use.
     */
    [[nodiscard]] bool PrepareBlocks(
        const SculptMesh&      mesh,
        const SculptMesh&      start,
        const VertexTree&      tree,
        const std::stop_token& stop);
    [[nodiscard]] bool PrepareDraw(const SculptMesh& mesh, const SculptMesh& start);
    [[nodiscard]] bool FitPlane(const SculptMesh* reference, bool strips);
    [[nodiscard]] bool ClipStrips(const glm::dvec3& offset);
    [[nodiscard]] bool FitScraper(double orientation);
};

/**
 * @brief Tests whether a preset needs a cloth constraint solve after its initial forces.
 * @param tool Active brush.
 * @return True for cloth simulation and fabric handle variants.
 */
[[nodiscard]] bool IsCloth(Tool tool) noexcept;

/**
 * @brief Tests whether the tool edits a property rather than coordinates.
 * @param tool Active brush.
 * @return True for color, mask and face-group brushes.
 */
[[nodiscard]] bool IsAttribute(Tool tool) noexcept;

}

#endif

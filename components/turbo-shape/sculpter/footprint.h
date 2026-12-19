/**
 * @file footprint.h
 * @brief Resolves mirror copies, falloff and surface measurements for a single brush sample.
 */

#ifndef TS_SCULPTER_FOOTPRINT_H
#define TS_SCULPTER_FOOTPRINT_H

#include "brushes/brush.h"
#include "sample.h"
#include "mask-mode.h"
#include "vertex-tree.h"

#include <array>
#include <cstdint>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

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
     * @return True for an effective footprint or a density query between coarse vertices.
     */
    [[nodiscard]] bool Prepare(
        const Surface::Mesh& mesh,
        const VertexTree&    tree,
        const Brush&         brush,
        const Sample&        sample,
        bool                 refinement = false);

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
     * @brief Unit area normal and plane offset relative to the brush center.
     */
    glm::dvec3 normal_{0.0};
    double     plane_ = 0.0;

    /**
     * @brief Accepted hit list, independent of the order of worker execution.
     */
    std::vector<Hit> hits_;

    /**
     * @brief Query scratch retained by the session, never by a history version.
     */
    std::vector<VertexTree::Candidate> candidates_;
    std::vector<size_t>                visited_;

    /**
     * @brief Unique affected faces and one reusable membership bit per slot.
     * Only bits for the previous patch need clearing.
     */
    std::vector<Surface::Face> faces_;
    std::vector<std::uint64_t> face_bits_;

    /**
     * @brief Longest squared side of the newly formed local patch.
     */
    double longest_squared_ = 0.0;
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

/**
 * @file planar-edit.h
 * @brief Stages an edit on a fixed support and checks face ownership after rebuilding.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PLANAR_EDIT_H
#define TS_SOLID_HELD_PLANAR_EDIT_H

#include "planar-history.h"
#include "solid/construct/planar-sheet.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Spatial trim records awaiting classification in one support chart.
 */
struct PlanarEdit {
    /**
     * @brief The source support, translated if this is an offset.
     */
    PlanarChart chart_;

    /**
     * @brief Retain the fitted plane's domain when copying faces between supports.
     */
    bool natural_domain_ = false;

    /**
     * @brief Retained raw poles may differ from re-evaluating the analytic frame by a few ulps.
     */
    std::optional<std::array<glm::dvec3, 4>> corners_;

    /**
     * @brief Starts an edit on the bounded plane of a solid face.
     */
    PlanarEdit() = default;

    /**
     * @brief Fits a single face while keeping the MakeFaceWithCurves trim start.
     * @param edges Curves in the selected chain order.
     * @param support Retained chart or null for a newly fitted plane.
     * @return Candidate sheet to check for a single simple rim.
     */
    [[nodiscard]] static std::optional<PlanarSheet> FitRim(
        std::vector<Curve> edges,
        const PlanarChart* support) {
        return PlanarSheet::Build(std::move(edges), support, true);
    }

    /**
     * @brief Carries the support definition across trimming and parallel offsets.
     * @param sheet Original sheet.
     */
    explicit PlanarEdit(const PlanarSheet& sheet)
        : chart_(sheet.chart_), natural_domain_(sheet.natural_domain_), corners_(sheet.corners_) {
    }

    /**
     * @brief Input-order spatial curves and corresponding source face, edge and loop ids.
     */
    std::vector<Curve>      edges_;
    std::vector<glm::uvec3> origins_;

    /**
     * @brief Existing curves indexed by original creation order, preserving vertex ownership.
     */
    std::span<const Curve>  original_;
    std::vector<glm::uvec3> retained_;
    glm::dvec3              shift_{};
    std::size_t             copies_ = 0;

    /**
     * @brief Adds an existing trim with an optional parallel translation.
     * @param sheet Boundary record.
     * @param face Source face.
     * @param loop Zero for the outer rim or the local hole number.
     * @param delta Translation of every homogeneous pole.
     * @return False on invalid incidence or an unrepresentable displacement.
     */
    [[nodiscard]] bool
    Copy(const PlanarSheet& sheet, std::uint32_t face, std::uint32_t loop, glm::dvec3 delta = {});

    /**
     * @brief Appends a straight spatial edge.
     * @param a Initial vertex.
     * @param b Final vertex.
     * @param origin Source face, edge and loop.
     * @return True for a finite nonempty edge.
     */
    [[nodiscard]] bool Line(glm::dvec3 a, glm::dvec3 b, glm::uvec3 origin);

    /**
     * @brief Detaches inner loops of an isolated face while retaining its exact UV curves.
     * @param sheet Single bounded source face with no other islands.
     * @param remove Inner loops to discard in original order.
     * @param history Optional output-to-input ids.
     * @return The same support with compacted incidence and original endpoint ownership.
     */
    [[nodiscard]] static std::optional<PlanarSheet> RemoveHoles(
        const PlanarSheet&             sheet,
        std::span<const unsigned char> remove,
        PlanarHistory*                 history);

    /**
     * @brief Rebuilds the sheet and protects island ownership before publishing history.
     * @param count Expected number of material faces.
     * @param history Optional result-to-source map.
     * @return Validated sheet or no value on a collapsed edge or change in nesting.
     */
    [[nodiscard]] std::optional<PlanarSheet> Finish(std::size_t count, PlanarHistory* history) &&;
};

}

#endif

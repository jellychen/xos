/**
 * @file
 * @brief Describes and evaluates printable rib, fork, fan, and diagonal support routes.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_ROUTE_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_ROUTE_H

#include "../../slice-options.h"
#include "support-footprint.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Maximum discrete tips in one fork. Continuous webs can carry longer rows.
 */
inline constexpr std::size_t kMaxForkTips = 8;

/**
 * @brief One buildable regional route in local XY, from a footing to a row of contacts.
 */
struct SupportRoute {
    /**
     * @brief Structure emitted by this route.
     */
    SupportForm form_ = SupportForm::NONE;
    /**
     * @brief Inclusive bottom and top support layer indices.
     */
    std::size_t bottom_ = 0, top_ = 0;
    /**
     * @brief Roof midpoint and XY displacement from that midpoint to the base.
     */
    glm::dvec2 center_{0.0}, base_shift_{0.0};
    /**
     * @brief Offset of the printable head center from its contact group centroid.
     */
    glm::dvec2 head_offset_{0.0};
    /**
     * @brief Unit vector along the longitudinal axis of the selected regional row.
     */
    glm::dvec2 direction_{1.0, 0.0};
    /**
     * @brief Distance between extreme required roof contacts in millimeters.
     */
    double span_ = 0.0;
    /**
     * @brief Transverse spread of the group's edited sites, used for bending about the row.
     */
    double transverse_span_ = 0.0;
    /**
     * @brief Number of contacts sharing this candidate.
     */
    std::size_t contacts_ = 0;
    /**
     * @brief Number of mutually bonded bead lanes across the web.
     */
    std::size_t lanes_ = 0;
    /**
     * @brief Ratio of allowable to demanded capacity at the limiting sizing constraint.
     */
    double stability_margin_ = 0.0;
    /**
     * @brief Minimum straight deposited core length below the full contact head, in millimeters.
     */
    double core_length_ = 0.0;
    /**
     * @brief Fixed lane spacing matching the extruded cross-section, in millimeters.
     */
    double pitch_ = 0.0;
    /**
     * @brief Reachable lateral motion per millimeter of vertical deposition.
     */
    double slope_ = 0.0;
    /**
     * @brief Z at and above which the complete contact pattern is retained.
     */
    double interface_z_ = 0.0;

    /**
     * @brief Returns the cross-web thickness limit used for sizing and band pruning.
     * @param options Process limits and optional calibrated maximum radius.
     * @return Maximum thickness in millimeters.
     */
    [[nodiscard]] double MaximumThickness(const SliceOptions& options) const noexcept;

    /**
     * @brief Chooses the lightest lane count satisfying section and stability constraints.
     * @param options Geometry, load case, and material limits.
     * @param layers Print schedule.
     * @param taperSelected Compact an already selected full-core route during balanced sizing.
     * @return True if an admissible width exists for this route.
     */
    [[nodiscard]] bool Size(
        const SliceOptions&    options,
        std::span<const Layer> layers,
        bool                   taperSelected = false) noexcept;

    /**
     * @brief Computes the deposited bead width that fills the fixed lane pitch.
     * @param layer Current deposition interval.
     * @return Width in millimeters.
     */
    [[nodiscard]] double Width(const Layer& layer) const noexcept;

    /**
     * @brief Gets the actual deposited capsule of one bonded lane.
     * @param section Envelope returned by Sections for this layer.
     * @param lane Lane index below lanes_.
     * @param width Actual bead width at this deposition height.
     * @return Lane in local XY, including its round ends.
     */
    [[nodiscard]] SupportFootprint
    Bead(const SupportFootprint& section, std::size_t lane, double width) const noexcept;

    /**
     * @brief Evaluates the exact center strokes and their conservative outer envelopes.
     * @param layers Print schedule.
     * @param index Deposition layer in the inclusive route interval.
     * @param sections Output buffer with one envelope per separate limb.
     * @return Number of populated envelopes.
     */
    [[nodiscard]] std::size_t Sections(
        std::span<const Layer>                      layers,
        std::size_t                                 index,
        std::array<SupportFootprint, kMaxForkTips>& sections) const noexcept;
};

}

#endif

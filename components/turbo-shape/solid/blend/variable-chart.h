/**
 * @file variable-chart.h
 * @brief Retains the native interval used to integrate an independently traced round.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_CHART_H
#define TS_SOLID_BLEND_VARIABLE_CHART_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies sm_FixupKnotVector in native run order without sorting its output.
 * @param basis Input basis before construction of the physical chart.
 * @return Raw knot candidates. Validate with Basis::Adopt before any geometric use.
 */
[[nodiscard]] std::vector<double> VariableKnotSpacing(const Basis& basis);

/**
 * @brief Outward physical chart of a normalized variable-radius band.
 * @details Only the integration surface retains extensions needed by curved UV trims.
 * The topology and display surface keep their original normalized intervals.
 */
struct VariableChart {
    /**
     * @brief The outward support and U bounds of the projected control polygons.
     */
    Surface    support_;
    glm::dvec2 range_{};

    /**
     * @brief Unexpanded physical contact interval on both longitudinal rails.
     */
    glm::dvec2 contacts_{};

    /**
     * @brief Distances used to set the lower and upper cap tolerances after the first drop.
     */
    glm::dvec2 gaps_{};

    /**
     * @brief Restores the physical knot spacing used when constructing a native band.
     * @param surface Integration support before or after clipping.
     * @return Corrected support or an empty surface for an unsafe knot arrangement.
     */
    [[nodiscard]] static Surface Conditioned(const Surface& surface);

    /**
     * @brief Expands the active interval by the projected end curve on the uncut support.
     * @param edge Spatial intersection in cap march order.
     * @param upper True for the terminal cap of the ordered chain.
     * @return False when the initial drop cannot be certified.
     */
    [[nodiscard]] bool Include(const Curve& edge, bool upper);

    /**
     * @brief Bounds a complete set of projected trim polygons on a full-width band.
     * @param surface Uncut physical support.
     * @param controls Euclidean UV control points of every trim in loop order.
     * @return Clipped travel interval before margin adjustment or no value for an
     * invalid domain or a partial transverse trim.
     */
    [[nodiscard]] static std::optional<glm::dvec2> Boundary(
        const Surface&              surface,
        std::span<const glm::dvec2> controls) noexcept;

    /**
     * @brief Restricts the physical support without cutting through the projected boundary.
     * @return True when the resulting natural interval contains the entire face interval.
     * Failure preserves both the interval and the support.
     */
    [[nodiscard]] bool Shrink();

    /**
     * @brief Attaches the finished integration chart to a validated band.
     * @param band Public tensor with normalized longitudinal knots.
     * @return An immutable candidate with independent query caches.
     */
    [[nodiscard]] Surface Bind(const Surface& band) const;

    /**
     * @brief Retrieves the chart stored by a projected round.
     * @param band Surface of the topological face.
     * @return Borrowed chart or null on any untagged surface.
     */
    [[nodiscard]] static const VariableChart* Find(const Surface& band) noexcept;
};

}

#endif

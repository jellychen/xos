/**
 * @file projector.h
 * @brief Finds surface parameters with a reusable grid of starts.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_PROJECTOR_H
#define TS_SOLID_SURFACE_PROJECTOR_H

#include "surface.h"
#include "trim-curve.h"

#include <array>

namespace XOS::TS::Solid {

/**
 * @brief Owns a surface snapshot and its candidate locations for repeated XYZ to UV queries.
 * @details Construction prepares the starts once. Project calls are read-only and thread-safe.
 */
class SurfaceProjector {
public:

    /**
     * @brief Keeps analytic supports directly and prepares knot-aware starts for numerical
     * searches.
     * @param surface Geometry retained by value through its immutable handle.
     */
    explicit SurfaceProjector(const Surface& surface);

    /**
     * @brief Finds parameters within the requested distance, trying the hint first.
     * @param point World-space target.
     * @param tolerance Nonnegative accepted distance in model units.
     * @param hint Optional native parameters for a local search.
     * @return A verified parameter pair or no value if the requested accuracy was not attained.
     */
    [[nodiscard]] std::optional<glm::dvec2> Project(
        const glm::dvec3&         point,
        double                    tolerance = 1.e-8,
        std::optional<glm::dvec2> hint      = {}) const noexcept;

    /**
     * @brief Projects a spatial curve in order and fits a continuous cubic UV path.
     * @details The previous projection selects the periodic branch. Checks sample
     * distances at the interpolation points and three interior points per piece.
     * @param edge Bounded spatial edge in increasing parameter order.
     * @param tolerance Maximum permitted sampled distance in model units.
     * @param ends Optional native endpoints shared with adjacent trims, checked like all samples.
     * @return Fitted parameter curve or no value for an unresolved projection or fit.
     */
    [[nodiscard]] std::optional<TrimCurve> Fit(
        const Curve&                             edge,
        double                                   tolerance = .001,
        std::optional<std::array<glm::dvec2, 2>> ends      = {}) const;

private:

    /**
     * @brief Bound surface and matching seed parameter and world positions.
     */
    Surface                                        surface_;
    std::vector<std::pair<glm::dvec2, glm::dvec3>> starts_;
};

}

#endif

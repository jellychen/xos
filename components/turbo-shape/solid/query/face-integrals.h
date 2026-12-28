/**
 * @file face-integrals.h
 * @brief Measures a face bounded by oriented UV splines.
 * @details Adapted from NVIDIA USD BRep SmFace.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_INTEGRALS_H
#define TS_SOLID_QUERY_FACE_INTEGRALS_H

#include "face-property.h"
#include "solid/surface/surface.h"

#include <array>
#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Surface integrals and oriented volume contributions at unit density.
 * @details Volume and its moments are meaningful for a complete oriented shell.
 * Each face must use the same computation origin.
 */
struct FaceIntegrals {
    /**
     * @brief Surface area and signed volume measured by flux along Z.
     */
    double area_ = 0., volume_ = 0.;

    /**
     * @brief Area groups 0 to 3 and volume groups 4 to 7, relative to the origin.
     * @details Each group of four stores first moments (x,y,z), squares (xx,yy,zz),
     * products (yz,zx,xy) and moments of inertia about the three coordinate axes.
     */
    std::array<glm::dvec3, 8> moments_{};

    /**
     * @brief Integrates a zero-thickness face over directed native parameter curves.
     * @param support Surface with unmodified parameter units.
     * @param boundary Closed oriented UV loops in order, with holes wound oppositely.
     * @param minimumV Lower edge of the integration domain in V.
     * @param estimatedArea Area scale for adaptive error control.
     * @param origin Computation origin in world coordinates.
     * @param distance Minimum distance from the origin to the face bounding box.
     * @param reversed Reverse the contribution to volume and volume moments only.
     * @param accuracy Desired relative accuracy.
     * @return All integral groups or no value for invalid inputs or failed evaluation.
     */
    [[nodiscard]] static std::optional<FaceIntegrals> Compute(
        const Surface&         support,
        std::span<const Curve> boundary,
        double                 minimumV,
        double                 estimatedArea,
        const glm::dvec3&      origin   = {},
        double                 distance = 0.,
        bool                   reversed = false,
        double                 accuracy = 1.e-9);

    /**
     * @brief Integrates the selected groups in a single pass over a zero-thickness face.
     * @details Unselected outputs are zero. The area error estimate is always active.
     * @param properties Nonempty union of supported property flags.
     * @param support Surface in its original parameter units.
     * @param boundary Oriented closed UV loops including holes.
     * @param minimumV Lower integration level.
     * @param estimatedArea Area estimate for step control.
     * @param origin Common computation origin.
     * @param distance Minimum distance to the face box from the origin.
     * @param reversed Negate signed volume contributions only.
     * @param accuracy Desired relative accuracy.
     * @return Requested components or no value on invalid input or nonconvergence.
     */
    [[nodiscard]] static std::optional<FaceIntegrals> ComputeSelected(
        FaceProperty           properties,
        const Surface&         support,
        std::span<const Curve> boundary,
        double                 minimumV,
        double                 estimatedArea,
        const glm::dvec3&      origin   = {},
        double                 distance = 0.,
        bool                   reversed = false,
        double                 accuracy = 1.e-9);
};

}

#endif

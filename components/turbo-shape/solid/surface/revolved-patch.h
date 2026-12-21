/**
 * @file revolved-patch.h
 * @brief Recovers a rotation and its optional primitive without changing the source chart.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_REVOLVED_PATCH_H
#define TS_SOLID_SURFACE_REVOLVED_PATCH_H

#include "surface.h"

namespace XOS::TS::Solid {

/**
 * @brief A single positive sweep with an increasing or decreasing axial profile.
 */
struct RevolvedPatch {
    /**
     * @brief Source meridian, rotation axis and original parameter order.
     */
    Revolution turn_;

    /**
     * @brief Positive angular extent in radians, measured from the first meridian.
     */
    double sweep_;

    /**
     * @brief Cylinder, frustum, sphere or ring torus when the meridian permits it.
     */
    std::optional<AxialForm> analytic_;

    /**
     * @brief Whether the analytic support normal opposes the source normal.
     */
    bool reversed_;
};

/**
 * @brief Verifies all control rows of a rational quadratic sweep in either tensor direction.
 * @param surface Original bounded NURBS chart.
 * @return Exact profile and support or no value for an uncertified or folded sweep.
 */
[[nodiscard]] std::optional<RevolvedPatch> RecognizeRevolution(const Surface& surface);

namespace Detail {

/**
 * @brief Finds a cylinder on an untagged tensor without allocating a profile.
 * @param surface Native tensor chart.
 * @return Verified cylinder or no value.
 */
[[nodiscard]] std::optional<AxialForm> SplineCylinder(const Surface& surface) noexcept;

/**
 * @brief Recovers the oriented carrier of a bounded rational quadratic arc.
 * @param curve Spatial edge candidate.
 * @param frame Receives the circle's center and orthonormal directions.
 * @return Radius or zero if no circular carrier was proven.
 */
[[nodiscard]] double CircularFrame(const Curve& curve, PlaneForm& frame) noexcept;

}

}

#endif

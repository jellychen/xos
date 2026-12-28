/**
 * @file profile.h
 * @brief Sweeps certified planar contours without exposing internal spline spans.
 * @details C++20 adaptation of SolidCore mesh reconstruction. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_PROFILE_H
#define TS_SOLID_MESH_PROFILE_H

#include "contour.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Constructs one physical wall per fitted line or partial arc.
 * @param rings Source contours in exterior-first order.
 * @param fitted Matching pieces, empty for an unchanged polygon.
 * @param frame Lower cap plane.
 * @param height Positive travel along the frame normal.
 * @param periodic Join both halves of each full circle into one face.
 * @param perimeter Total fitted length in mm on success.
 * @return Verified body or an invalid handle when the fitted section cannot be sewn.
 */
[[nodiscard]] Body SweepLoops(
    std::span<const std::vector<glm::dvec2>>    rings,
    std::span<const std::vector<SketchSegment>> fitted,
    const PlaneForm&                            frame,
    double                                      height,
    bool                                        periodic,
    double&                                     perimeter);

}

#endif

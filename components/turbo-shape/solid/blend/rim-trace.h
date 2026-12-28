/**
 * @file rim-trace.h
 * @brief Traces the contact rails of a planar end against a cylindrical wall.
 * @details Adapted from NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RIM_TRACE_H
#define TS_SOLID_BLEND_RIM_TRACE_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

class Body;

/**
 * @brief A ruled chamfer with the two unoffset supports and their contact curves.
 * @details Both UV curves run in increasing sheet U, with Z zero. The corresponding
 * spatial curves are the V endpoint isocurves of the sheet. The wall contact is
 * approximate. These three supports alone do not constitute a closed body.
 */
struct RimTrace {
    /**
     * @brief Ruled sheet, rational cylinder and affine cap in the same world frame.
     */
    Surface sheet_, wall_, cap_;

    /**
     * @brief Cubic parameters in the native wall and cap domains, with the sheet knots.
     */
    Curve wall_uv_, cap_uv_;

    /**
     * @brief True when the wall is at V zero and the cap at V one.
     */
    bool upper_;
};

/**
 * @brief Traces both native trims and the chamfer in a single march.
 * @param radius Stock radius.
 * @param height Axial length of the cylinder.
 * @param setback Equal setback on the wall and cap.
 * @param upper Selects the far end of the cylinder.
 * @param frame Right-handed orthonormal base. The seam lies on the positive U ray.
 * @return Synchronized support curves or no value for a failed or folded trace.
 */
[[nodiscard]] std::optional<RimTrace> TraceChamferRim(
    double           radius,
    double           height,
    double           setback,
    bool             upper,
    const PlaneForm& frame = {});

/**
 * @brief Builds an untrimmed linear chamfer sheet on a full cylinder with equal setbacks.
 * @param radius Outer cylinder radius in model units.
 * @param height Positive axial length of the stock.
 * @param setback Amount removed on each support.
 * @param upper True for the end at height, false for the end at zero.
 * @param frame Right-handed orthonormal base, with the seam on the positive U ray.
 * @return Cubic by linear contact surface or an invalid handle if tracing fails.
 */
[[nodiscard]] Surface ChamferRimSurface(
    double           radius,
    double           height,
    double           setback,
    bool             upper,
    const PlaneForm& frame = {});

/**
 * @brief Builds the complete external chamfer sheet from either half of a circular rim.
 * @param body Untrimmed cylindrical stock, optionally with a concentric bore.
 * @param edge Native outer rim edge on the chosen cap.
 * @param setback Positive setback smaller than the wall thickness and height.
 * @return Untrimmed sheet or no surface for unsupported stock or an invalid selection.
 */
[[nodiscard]] Surface ChamferRimSurface(const Body& body, std::size_t edge, double setback);

}

#endif

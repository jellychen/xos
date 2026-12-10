/**
 * @file
 * @brief Declares the variable-width tracer for closed thin shells.
 */

#ifndef PRINTER_SLICER_PASSES_WALLS_TRACE_THIN_RING_H
#define PRINTER_SLICER_PASSES_WALLS_TRACE_THIN_RING_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Computes the largest local bead that stays clear of every nearby edge.
 * @param section Model's indexed boundaries.
 * @param a First local centerline endpoint.
 * @param b Second local centerline endpoint.
 * @param maximum Nominal bead width in millimeters.
 * @return Fitted width in millimeters.
 */
[[nodiscard]] double
FittedBeadWidth(const EdgeIndex& section, glm::dvec2 a, glm::dvec2 b, double maximum);

/**
 * @brief Recovers closed beads in narrow islands bounded by two convex rings.
 * @param section Indexed boundaries in local coordinates.
 * @param origin Offset from local coordinates to input XY.
 * @param options Nominal extrusion width and output budget.
 * @param stop Cooperative cancellation.
 * @param layer Source and destination layer.
 * @param recovered Marks contours covered by the successful annular paths.
 * @return Failure or NONE. Unsupported geometry leaves the layer unchanged.
 */
[[nodiscard]] SliceError TraceThinRings(
    const EdgeIndex&    section,
    glm::dvec2          origin,
    const SliceOptions& options,
    std::stop_token     stop,
    Layer&              layer,
    std::vector<bool>&  recovered);

}

#endif

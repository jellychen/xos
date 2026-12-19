/**
 * @file quad-refine.h
 * @brief Fits a closed all-quad solid with fixed connectivity and layout limits.
 */

#ifndef TS_TRIS_QUAD_REFINE_H
#define TS_TRIS_QUAD_REFINE_H

#include "quad-audit.h"

namespace XOS::TS::Detail::Grid {

/**
 * @brief Improves both directed distances while retaining every edge and corner.
 * @param original Unreduced triangle mesh.
 * @param source Closest-point index of the original.
 * @param mesh Audited, privately owned layout replaced only on improvement.
 * @param report Quality of the supplied layout, updated with the accepted placement.
 * @param rms Area-weighted two-sided error, or zero to measure it on demand.
 * @param volumeLimit Maximum permitted relative volume drift per component.
 * @return Whether a better audited placement was found.
 */
[[nodiscard]] bool RefineShape(
    const Field&             original,
    const TriangleProjector& source,
    Soup&                    mesh,
    QuadReport&              report,
    double                   rms,
    double                   volumeLimit);
}

#endif

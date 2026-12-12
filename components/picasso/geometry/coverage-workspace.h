/**
 * @file coverage-workspace.h
 * @brief Bounded reuse of subdivision, scan edges and analytic row storage.
 */

#ifndef XOS_PICASSO_GEOMETRY_COVERAGE_WORKSPACE_H
#define XOS_PICASSO_GEOMETRY_COVERAGE_WORKSPACE_H

#include "scan-edge.h"
#include "contour.h"
#include "trapezoid.h"

#include <cstdint>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Owns scratch buffers for synchronous scan conversion by a single canvas.
 */
struct CoverageWorkspace {
    /**
     * @brief Reusable single-contour subdivision and its ordered vertices.
     */
    std::vector<Contour> contours_;

    /**
     * @brief Trapezoid capacity recovered after painting the previous shape.
     */
    std::vector<Trapezoid> spans_;

    /**
     * @brief Bounded binary edge capacity borrowed and returned by each synchronous fill.
     */
    std::vector<ScanEdge> edges_;

    /**
     * @brief Adjacent arrays of edge areas and prefix deltas, including the final sentinel.
     */
    std::vector<double> areas_;

    /**
     * @brief One bit for every column where an area or prefix delta may change.
     */
    std::vector<std::uint64_t> touched_;
};

}

#endif

/**
 * @file
 * @brief Defines one routed section of a branching support for mechanical analysis.
 */

#ifndef PRINTER_SLICER_PHYSICS_SUPPORT_BRANCH_H
#define PRINTER_SLICER_PHYSICS_SUPPORT_BRANCH_H

#include <cstddef>
#include <limits>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Models one circular cross-section and its route to the supporting layer below.
 */
struct SupportBranch {
    /**
     * @brief Center of a branch in local XY coordinates.
     */
    glm::dvec2 center_;
    /**
     * @brief Radius to the outside of the supporting bead.
     */
    double radius_;
    /**
     * @brief Index into the next lower support layer, or the disconnected sentinel.
     */
    std::size_t parent_ = std::numeric_limits<std::size_t>::max();
    /**
     * @brief Number of sampled contacts attached directly to this section.
     */
    std::size_t tip_count_ = 0;
    /**
     * @brief Maximum eccentricity of the directly attached contacts in millimeters.
     */
    double tip_offset_ = 0.0;
    /**
     * @brief Largest outer radius permitted by nearby model geometry, in millimeters.
     */
    double radius_limit_ = std::numeric_limits<double>::infinity();
    /**
     * @brief Set after the lower attachment has been verified.
     */
    bool anchored_ = false;
};

}

#endif

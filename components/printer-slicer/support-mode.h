/**
 * @file
 * @brief Defines selectable support geometries and allowed contact surfaces.
 */

#ifndef PRINTER_SLICER_SUPPORT_MODE_H
#define PRINTER_SLICER_SUPPORT_MODE_H

namespace XOS::PrinterSlicer {

/**
 * @brief Selects the geometry used below overhangs.
 */
enum class SupportPattern {
    /**
     * @brief Parallel rectilinear ribs throughout the support.
     */
    LINES,
    /**
     * @brief Orthogonal layers of rectilinear ribs.
     */
    GRID,
    /**
     * @brief Tapered branches with model clearance checks and a bed-connected root.
     */
    TREE,
};

/**
 * @brief Controls support placement for rectilinear projections.
 */
enum class SupportPlacement {
    /**
     * @brief Retains vertical support columns connected directly to the build plate.
     */
    BUILD_PLATE,
    /**
     * @brief Also permits support columns to start on the top of the model.
     */
    EVERYWHERE,
};

}

#endif

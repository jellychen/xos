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
    /**
     * @brief Choose and combine support structures beneath individual overhangs.
     */
    AUTO,
};

/**
 * @brief Identifies the support geometry that produced a deposited path.
 */
enum class SupportForm {
    /**
     * @brief Model extrusion or a custom path with no declared support form.
     */
    NONE,
    /**
     * @brief A continuous vertical rib.
     */
    RIB,
    /**
     * @brief A crossed rectilinear support lattice.
     */
    GRID,
    /**
     * @brief A rooted stem or fork with discrete tip contacts.
     */
    TREE,
    /**
     * @brief A tapered web carrying a continuous row of contacts.
     */
    FAN,
    /**
     * @brief An inclined strut delivering its load to a qualified footing.
     */
    GUSSET,
};

/**
 * @brief Controls which surfaces can carry rectilinear or automatic supports.
 */
enum class SupportPlacement {
    /**
     * @brief Require all roots to start on the build plate.
     */
    BUILD_PLATE,
    /**
     * @brief Also permit roots on the top of the printed model.
     */
    EVERYWHERE,
};

}

#endif

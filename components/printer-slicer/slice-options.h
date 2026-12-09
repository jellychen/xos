/**
 * @file
 * @brief Defines layer planning and extrusion parameters.
 */

#ifndef PRINTER_SLICER_SLICE_OPTIONS_H
#define PRINTER_SLICER_SLICE_OPTIONS_H

#include "support-mode.h"
#include "tree-support-mechanics.h"

#include <cstddef>
#include <optional>

namespace XOS::PrinterSlicer {

/**
 * @brief Controls the built-in single-material FFF stages.
 */
struct SliceOptions {
    /**
     * @brief Maximum regular layer height in millimeters.
     */
    double layer_height_ = 0.20;
    /**
     * @brief First layer height in millimeters, or zero to use the regular maximum.
     */
    double first_layer_height_ = 0.0;
    /**
     * @brief Approximate maximum stair-step normal error in millimeters, or zero for fixed layers.
     */
    double cusp_tolerance_ = 0.0;
    /**
     * @brief Adaptive layer floor in millimeters, subject to the final remainder.
     */
    double minimum_layer_height_ = 0.08;
    /**
     * @brief Nominal deposited width in millimeters.
     */
    double line_width_ = 0.45;
    /**
     * @brief Number of wall passes, including the exterior pass.
     */
    std::size_t wall_count_ = 2;
    /**
     * @brief Number of layers filled beneath locally exposed top surfaces.
     */
    std::size_t top_layers_ = 3;
    /**
     * @brief Number of layers filled above locally exposed bottom surfaces.
     */
    std::size_t bottom_layers_ = 3;
    /**
     * @brief Fraction of interior fill rows, from zero to one.
     */
    double infill_density_ = 0.18;
    /**
     * @brief Base hatch angle in degrees. Successive layers alternate by 90 degrees.
     */
    double infill_angle_ = 45.0;
    /**
     * @brief Whether to classify rectangular hatch spans with material at both bridge ends.
     */
    bool detect_bridges_ = true;
    /**
     * @brief Choose a layer hatch direction for anchoring bridges when adjacent sections differ.
     */
    bool auto_bridge_direction_ = true;
    /**
     * @brief Whether to enable build-plate projections for unsupported model sections.
     */
    bool generate_supports_ = false;
    /**
     * @brief Support geometry used beneath detected overhangs.
     */
    SupportPattern support_pattern_ = SupportPattern::LINES;
    /**
     * @brief Optional calibrated section sizing for bed-connected tree supports.
     */
    std::optional<TreeSupportMechanics> tree_mechanics_{};
    /**
     * @brief Permitted landing points for rectilinear support projections.
     */
    SupportPlacement support_placement_ = SupportPlacement::BUILD_PLATE;
    /**
     * @brief Upper rectilinear support layers printed with dense ribs.
     */
    std::size_t support_interface_layers_ = 2;
    /**
     * @brief Most shallow unsupported surface angle above horizontal, in degrees.
     */
    double support_angle_ = 45.0;
    /**
     * @brief Separation between model and support in XY, in millimeters.
     */
    double support_xy_gap_ = 0.35;
    /**
     * @brief Minimum clearance below an overhang, in millimeters.
     */
    double support_z_gap_ = 0.20;
    /**
     * @brief Fraction of solid line density used by support structures.
     */
    double support_density_ = 0.25;
    /**
     * @brief Whether to run the toolpath stage after producing contours.
     */
    bool generate_toolpaths_ = true;
    /**
     * @brief Worker count, or zero to use hardware concurrency. One runs serially.
     */
    std::size_t workers_ = 0;
    /**
     * @brief Maximum number of layer records accepted for one job.
     */
    std::size_t max_layers_ = 100000;
    /**
     * @brief Maximum number of extrusion paths accepted on a layer.
     */
    std::size_t max_paths_per_layer_ = 200000;
};

}

#endif

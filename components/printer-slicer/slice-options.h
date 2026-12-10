/**
 * @file
 * @brief Defines layer planning and extrusion parameters.
 */

#ifndef PRINTER_SLICER_SLICE_OPTIONS_H
#define PRINTER_SLICER_SLICE_OPTIONS_H

#include "support-contact.h"
#include "support-mode.h"
#include "tree-support-mechanics.h"

#include <cstddef>
#include <optional>
#include <vector>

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
     * @brief Choose a regional hatch direction for anchoring bridges when adjacent sections differ.
     */
    bool auto_bridge_direction_ = true;
    /**
     * @brief Whether to generate the selected support structures below overhangs.
     */
    bool generate_supports_ = false;
    /**
     * @brief Support geometry used beneath detected overhangs.
     */
    SupportPattern support_pattern_ = SupportPattern::LINES;
    /**
     * @brief Optional calibrated stiffness, strength, and loads for tree and automatic supports.
     */
    std::optional<TreeSupportMechanics> tree_mechanics_{};
    /**
     * @brief Permitted landing points for rectilinear and automatic supports.
     */
    SupportPlacement support_placement_ = SupportPlacement::BUILD_PLATE;
    /**
     * @brief Upper contact layers. Rectilinear modes print dense ribs and automatic routes retain
     * their tips.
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
     * @brief Support density. Automatic sampling uses at least four line widths between nominal
     * sites.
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
    /**
     * @brief Optional replacements for individual automatic contacts from a previous slice.
     */
    std::vector<SupportContact> support_contact_edits_{};
    /**
     * @brief Maximum units of candidate and layer evaluation in the automatic support search.
     */
    std::size_t max_support_search_steps_ = 25000000;
    /**
     * @brief Deposit exposed top fill in monotonic order with the machine's top-surface settings.
     */
    bool finish_top_surfaces_ = false;
    /**
     * @brief Add a low-flow finishing pass after the last solid skin on exposed regions.
     */
    bool iron_top_surfaces_ = false;
    /**
     * @brief Verified free bridge span in millimeters for avoiding trapped automatic supports.
     * Zero keeps explicit support planning. Calibrate using the actual material and cooling.
     */
    double cavity_bridge_span_mm_ = 0.0;
    /**
     * @brief Bridge overlap on each backing ledge in millimeters. Zero uses the whole anchored
     * stroke.
     */
    double bridge_anchor_mm_ = 0.0;
};

}

#endif

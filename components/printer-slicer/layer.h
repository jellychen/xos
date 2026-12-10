/**
 * @file
 * @brief Defines an ordered output record for one deposited layer.
 */

#ifndef PRINTER_SLICER_LAYER_H
#define PRINTER_SLICER_LAYER_H

#include "contour.h"
#include "support-contact.h"
#include "toolpath.h"

#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Stores the deposition interval, sample height, and derived geometry.
 */
struct Layer {
    /**
     * @brief Bottom of the deposition interval relative to bed Z zero, in millimeters.
     */
    double bottom_z_ = 0.0;
    /**
     * @brief Print Z at the top of the layer in millimeters.
     */
    double top_z_ = 0.0;
    /**
     * @brief Actual cross-section plane within the layer in millimeters.
     */
    double sample_z_ = 0.0;
    /**
     * @brief Outer and hole boundaries in input XY coordinates.
     */
    std::vector<Contour> contours_;
    /**
     * @brief Extrusion paths in input XY coordinates, with walls first.
     */
    std::vector<Toolpath> paths_;
    /**
     * @brief True when a wall offset has open fragments or a region is too small for a route.
     */
    bool has_unresolved_walls_ = false;
    /**
     * @brief Automatic support contacts on this model underside, in input XY.
     */
    std::vector<SupportContact> support_contacts_{};
};

}

#endif

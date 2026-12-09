/**
 * @file
 * @brief Defines the boundary of a layer region.
 */

#ifndef PRINTER_SLICER_CONTOUR_H
#define PRINTER_SLICER_CONTOUR_H

#include <vector>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Stores a ring with implicit closure and material to its left.
 */
struct Contour {
    /**
     * @brief Boundary vertices in millimeters without a repeated closing point.
     */
    std::vector<glm::dvec2> points_;
    /**
     * @brief True for clockwise holes. Counterclockwise islands are exterior rings.
     */
    bool hole_ = false;
};

}

#endif

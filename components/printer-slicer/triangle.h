/**
 * @file
 * @brief Defines a positioned model triangle in millimeters.
 */

#ifndef PRINTER_SLICER_TRIANGLE_H
#define PRINTER_SLICER_TRIANGLE_H

#include <array>

#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Represents an input triangle with three positions in model coordinates.
 */
struct Triangle {
    /**
     * @brief Triangle corners in millimeters. Shared corners must match exactly.
     */
    std::array<glm::dvec3, 3> vertices_;
};

}

#endif

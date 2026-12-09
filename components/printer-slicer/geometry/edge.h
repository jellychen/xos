/**
 * @file
 * @brief Represents one polygon boundary edge.
 */

#ifndef PRINTER_SLICER_GEOMETRY_EDGE_H
#define PRINTER_SLICER_GEOMETRY_EDGE_H

#include <cstddef>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Stores local endpoints and the owner ring.
 */
struct Edge {
    /**
     * @brief Start endpoint in millimeters.
     */
    glm::dvec2 a_;
    /**
     * @brief End endpoint in millimeters.
     */
    glm::dvec2 b_;
    /**
     * @brief Contour index in the owning layer.
     */
    std::size_t ring_;
};

}

#endif

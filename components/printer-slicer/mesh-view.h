/**
 * @file
 * @brief Defines the indexed input geometry.
 */

#ifndef PRINTER_SLICER_MESH_VIEW_H
#define PRINTER_SLICER_MESH_VIEW_H

#include "triangle.h"

#include <array>
#include <cstdint>
#include <span>

#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Borrows a closed triangle mesh in millimeters for the duration of a slice.
 */
struct MeshView {
    /**
     * @brief Position array for indexed input. The minimum referenced Z becomes bed Z zero.
     */
    std::span<const glm::dvec3> vertices_{};
    /**
     * @brief Triangle vertex indices. Exact coincident positions are welded.
     */
    std::span<const std::array<std::uint32_t, 3>> triangles_{};
    /**
     * @brief Direct triangle input. Leave both indexed arrays empty when using this mode.
     */
    std::span<const Triangle> faces_{};
};

}

#endif

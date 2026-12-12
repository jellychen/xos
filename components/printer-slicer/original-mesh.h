/**
 * @file
 * @brief Owns the input-coordinate geometry retained by a sliced model.
 */

#ifndef PRINTER_SLICER_ORIGINAL_MESH_H
#define PRINTER_SLICER_ORIGINAL_MESH_H

#include "mesh-view.h"

#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Owns referenced vertices and original triangle order and winding after exact welding.
 */
struct OriginalMesh {
    /**
     * @brief Unique referenced vertices in the original coordinate frame, in millimeters.
     */
    std::vector<glm::dvec3> vertices_;
    /**
     * @brief Input faces indexing the owned vertices, including horizontal faces.
     */
    std::vector<std::array<std::uint32_t, 3>> triangles_;
    /**
     * @brief Input Z corresponding to zero on the build plate.
     */
    double bed_z_ = 0.0;

    /**
     * @brief Borrows the retained geometry for the lifetime of its unchanged buffers.
     * @return Indexed input suitable for slicing again.
     */
    [[nodiscard]] MeshView View() const noexcept {
        return {vertices_, triangles_};
    }
};

}

#endif

/**
 * @file mesh-view.h
 * @brief Expose the original indexed mesh arrays to a recorded kernel.
 */

#ifndef PARALLIX_CORE_NODES_MESH_VIEW_H
#define PARALLIX_CORE_NODES_MESH_VIEW_H

#include "vector.h"

namespace XOS::Parallix {

/**
 * @brief Borrow immutable mesh arrays from a hierarchy for the current recording.
 */
struct MeshView {
    /**
     * @brief Table or device hierarchy binding.
     */
    Value table_;

    /**
     * @brief Number of embedded triangles.
     */
    Value face_count_;

    /**
     * @brief Number of original vertices, including unreferenced points.
     */
    Value point_count_;

    /**
     * @brief Resolve a flat triangle corner.
     * @param corner Three times the face ID plus the local vertex.
     * @return Original vertex ID or UINT32_MAX for a missing corner.
     * @throws std::logic_error For invalid scope or operand types.
     */
    [[nodiscard]] Value Index(Value corner) const;

    /**
     * @brief Read an original position by vertex ID.
     * @param vertex Original point index.
     * @return XYZ position, or zero outside the vertex array.
     * @throws std::logic_error For invalid scope or operand types.
     */
    [[nodiscard]] Vector3 Point(Value vertex) const;

    /**
     * @brief Read an original velocity by vertex ID.
     * @param vertex Original point index.
     * @return XYZ velocity, or zero outside the velocity array.
     * @throws std::logic_error For invalid scope or operand types.
     */
    [[nodiscard]] Vector3 Velocity(Value vertex) const;
};

/**
 * @brief Inspect original positions, velocities and corner indices.
 * @param table Triangle hierarchy, optionally built on the device.
 * @return A read-only mesh view with triangle and vertex counts.
 * @throws std::logic_error For invalid scope or operand types.
 */
[[nodiscard]] MeshView MeshGet(Value table);

namespace Detail {

/**
 * @brief Locate a validated coordinate block after the hierarchy and group directory.
 * @param table Packed mesh binding.
 * @return First word of the face block, or the storage size on truncation.
 * @throws std::logic_error For invalid scope or operand types.
 */
[[nodiscard]] Value MeshPayload(Value table);

}  // namespace Detail

}  // namespace XOS::Parallix

#endif

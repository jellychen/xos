/**
 * @file circular-sheet.h
 * @brief Defines exact oriented disks and annuli with independent circular trim vertices.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_CIRCULAR_SHEET_H
#define TS_SOLID_TOPO_CIRCULAR_SHEET_H

#include "solid/curve/curve.h"
#include "solid/surface/plane.h"
#include "solid/tessellation/render-mesh.h"

#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief A planar face with one circular exterior and an optional concentric hole.
 * @details This open surface has no enclosed volume. The positive normal is U cross V.
 */
struct CircularSheet {
    /**
     * @brief Center and orthonormal axes. U points at the outer loop's seam vertex.
     */
    PlaneForm plane_;

    /**
     * @brief Radii in model units. Zero inner radius selects a disk.
     */
    double radius_ = 0., inner_radius_ = 0.;

    /**
     * @brief Inner seam angle from U towards V in radians, zero for a disk.
     */
    double inner_angle_ = 0.;

    /**
     * @brief Checks the frame, separability of both loops and finite area.
     * @return True when the exact sheet is valid.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Measures the exact area with the optional hole removed.
     * @return Square model units, or zero on invalid input.
     */
    [[nodiscard]] double Area() const noexcept;

    /**
     * @brief Creates an oriented rational quadratic trim in world coordinates.
     * @param inner Select the clockwise hole instead of the counterclockwise exterior.
     * @return Closed curve beginning at its own seam, empty for invalid or missing loops.
     */
    [[nodiscard]] std::optional<Curve> Rim(bool inner = false) const;

    /**
     * @brief Samples a disk or concentric annulus with continuous planar UV coordinates.
     * @param tolerance Combined chord and float packing allowance in model units.
     * @param origin World origin subtracted before packing.
     * @return A manifold patch with one or two boundary rings, or an empty failure.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01, const glm::dvec3& origin = {})
        const;
};

}

#endif

/**
 * @file planar-mesh.h
 * @brief Triangulates planar outlines in their source coordinate and index order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_PLANAR_MESH_H
#define TS_SOLID_TESSELLATION_PLANAR_MESH_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief An oriented planar fill with input corners retained once per ring.
 */
struct PlanarMesh {
    /**
     * @brief Flat ring coordinates and counterclockwise indices. Empty on failure.
     */
    std::vector<glm::dvec2> points_;
    std::vector<glm::uvec3> triangles_;

    /**
     * @brief Input or triangulation diagnostic.
     */
    BodyStatus status_ = BodyStatus::INVALID_PROFILE;

    /**
     * @brief Checks that the full fill passed its area and oriented edge audits.
     * @return True on success.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == BodyStatus::SUCCESS;
    }
};

/**
 * @brief Fills the exterior and retains all interior holes without adding boundary points.
 * @param loops Outer ring then simple, non-touching holes. Either winding and one repeated
 * closing point are allowed. At most 4096 distinct corners and 64 holes.
 * @return Source points without closing duplicates and counterclockwise triangles.
 */
[[nodiscard]] PlanarMesh TriangulatePlanar(std::span<const std::vector<glm::dvec2>> loops);

/**
 * @brief Fills a sketch in its two-dimensional coordinate system.
 * @param region Sketch with an exterior and disjoint holes. The world frame is unused.
 * @return A complete planar mesh in the original input order or a diagnostic.
 */
[[nodiscard]] PlanarMesh TriangulatePlanar(const Region& region);

}

#endif

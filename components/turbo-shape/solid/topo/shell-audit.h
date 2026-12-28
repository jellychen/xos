/**
 * @file shell-audit.h
 * @brief Checks contact between nonadjacent faces in an indexed planar shell.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_SHELL_AUDIT_H
#define TS_SOLID_TOPO_SHELL_AUDIT_H

#include "solid/tessellation/render-mesh.h"

#include <span>

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Checks welded vertex fans, connectivity and geometric contacts after float rounding.
 * @param mesh Complete provisional buffers. Weld indices become actual vertex indices.
 * @param count Number of canonical positions.
 * @return True only for an oriented and embedded packed triangle boundary.
 */
[[nodiscard]] bool AuditPackedShell(RenderMesh& mesh, unsigned count);

/**
 * @brief Checks reciprocal directed edges, a single fan at each vertex and connectivity.
 * @param count Number of canonical positions after welding.
 * @param triangles Indexed triangles on those positions.
 * @return True for one closed, consistently oriented topological two-manifold.
 */
[[nodiscard]] bool ClosedTriangleFans(std::size_t count, std::span<const glm::uvec3> triangles);

/**
 * @brief Tests a closed oriented triangle boundary for penetration or unintended contact.
 * @param points Finite positions with dense indices.
 * @param triangles Nondegenerate triangles whose edges pair in opposite directions.
 * @param labels Independently validated source faces, empty to check every pair.
 * @param tolerance Absolute separation threshold in the coordinate system of the points.
 * @return True when the shell is separated except at incident vertices and shared edges.
 */
[[nodiscard]] bool SeparatedShell(
    std::span<const glm::dvec3>    points,
    std::span<const glm::uvec3>    triangles,
    std::span<const std::uint32_t> labels,
    double                         tolerance);

}

}

#endif

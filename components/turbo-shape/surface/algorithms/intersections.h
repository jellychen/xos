/**
 * @file intersections.h
 * @brief Checks both the halfedge complex and contacts in its triangulated geometry.
 */

#ifndef TS_SURFACE_ALGORITHMS_INTERSECTIONS_H
#define TS_SURFACE_ALGORITHMS_INTERSECTIONS_H

#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Rejects invalid connectivity, incomplete triangulation and nonincident contacts.
 * @param mesh Unmodified candidate surface, borrowed for the duration of the check.
 * @param requireClosed Require a nonempty mesh without any boundary.
 * @return True if the topological and floating-point triangle tests both pass.
 * @details Uses the modeling diagonal on quads and projected ears on polygons.
 * Near contacts may be rejected conservatively. This does not test shell nesting or volume.
 */
[[nodiscard]] bool IsManifoldWithoutIntersections(const Mesh& mesh, bool requireClosed = false);

}

#endif

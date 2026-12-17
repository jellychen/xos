/**
 * @file subdivision.h
 * @brief Subdivision for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_SUBDIVISION_H
#define TS_SURFACE_ALGORITHMS_SUBDIVISION_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Selects the boundary handling used for halfedge connectivity.
 */
enum class BoundaryHandling {
    /**
     * @brief Interpolate boundary samples during refinement.
     */
    INTERPOLATE,

    /**
     * @brief Keep boundary vertices fixed during refinement.
     */
    PRESERVE
};

/**
 * @brief Perform one step of Catmull-Clark subdivision.
 * @details See catmull_1978_recursively for details.
 * @param mesh The input mesh, modified in place.
 * @param boundaryHandling Specify to interpolate or preserve boundary edges.
 */
void CatmullClarkSubdivision(
    Mesh&            mesh,
    BoundaryHandling boundaryHandling = BoundaryHandling::INTERPOLATE);

/**
 * @brief Perform one step of linear quad-tri subdivision.
 * @details Suitable for mixed quad/triangle meshes.
 * @param mesh The input mesh, modified in place.
 */
void LinearSubdivision(Mesh& mesh);

}

#endif

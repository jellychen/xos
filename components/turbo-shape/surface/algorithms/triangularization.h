/**
 * @file triangularization.h
 * @brief Triangularization for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_TRIANGULARIZATION_H
#define TS_SURFACE_ALGORITHMS_TRIANGULARIZATION_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

namespace Detail {

/**
 * @brief Splits the source polygons in order, stopping at the first unsplittable ring.
 * @param mesh Private candidate to discard on failure.
 * @return True if every polygon has been triangulated.
 */
[[nodiscard]] bool SplitPolygons(Mesh& mesh);

}

/**
 * @brief Triangulate all faces in mesh by applying Triangulate().
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void Triangulate(Mesh& mesh);

/**
 * @brief Minimizes the sum of squared triangle areas over legal splits of one face.
 * @param mesh Surface mesh with valid halfedge connectivity.
 * @param f Face handle in the active mesh.
 * @details Leaves the face unchanged when the required diagonals are occupied.
 * Use FaceOps::OP::Triangulate for a checked, transactional whole-mesh edit.
 */
void Triangulate(Mesh& mesh, Face f);

}

#endif
